// gpu-matmul: reference numbers and shader binaries from macOS for the G15
// compute work on Linux (TRACE.md run Q).
//
//   clang -fobjc-arc -O2 -mmacosx-version-min=14.0 -arch arm64 \
//       -framework Metal -framework MetalPerformanceShaders -framework Foundation \
//       matmul.m -o gpu-matmul
//
//   ./gpu-matmul bench          timings: same tiled matmul as Linux, simdgroup
//                               matmul, MPS, ALU peak, register / threadgroup sweeps
//   ./gpu-matmul info           pipeline limits per kernel (no dispatch)
//   ./gpu-matmul archive DIR    one MTLBinaryArchive per kernel in DIR
//   ./gpu-matmul sg             run T: SIMD shuffles / reductions and
//                               threadgroup atomics, one 64-thread group
//                               each, outputs printed (their encodings come
//                               from `archive`)
//   ./gpu-matmul trace          each kernel once, small, 3 s apart, MARK lines
//                               (for the hypervisor trace of the launch words)
//   ./gpu-matmul render         one render pass per target configuration
//                               (RGBA8, RGBA16F, 2 / 4 targets, 2x / 4x MSAA),
//                               3 s apart, MARK lines, pixels checked
//   ./gpu-matmul rarchive DIR   one MTLBinaryArchive per render pipeline
//   ./gpu-matmul zrender        multisampled depth/stencil (run R): per
//                               configuration a pass that clears and stores
//                               depth, then one that loads it, 3 s apart,
//                               MARK lines, pixels checked
//   ./gpu-matmul zarchive DIR   one MTLBinaryArchive per zrender pipeline
//   ./gpu-matmul rburst [N]     native reference for Linux row 19: N tiny
//                               render passes (64x64, clear + one draw, 8
//                               targets in turn), us per pass for: one
//                               command buffer each, all in one command
//                               buffer, two queues in turn, waiting after
//                               each (fully serial)
//   ./gpu-matmul rheavy [N] [MS] [VMS] run S: N render passes of ~MS ms GPU
//                               time (default 8, 200), heavy fragment or
//                               vertex shader, MARK per mode, GPU start/end
//                               per command buffer (do they overlap?).
//                               Heavy vertex passes target VMS ms (default
//                               12): macOS rejects a vertex job after ~20 ms.
//
// Every matmul checks 256 sampled elements against the CPU.

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <MetalPerformanceShaders/MetalPerformanceShaders.h>
#include <math.h>
#include <unistd.h>

static NSString *const kSource = @
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"#ifndef KSTEP\n#define KSTEP 32\n#endif\n"
"#ifndef R\n#define R 8\n#endif\n"
"#ifndef TW\n#define TW 256\n#endif\n"
// Port of Linux g15-compute bench variant 4: 64x64 output tile per 256
// threads, 4x4 per thread, KSTEP-deep tiles in threadgroup memory.
"kernel void mm_tile(device const float *A [[buffer(0)]], device const float *B [[buffer(1)]],\n"
"                    device float *C [[buffer(2)]], constant uint &n [[buffer(3)]],\n"
"                    uint2 lid [[thread_position_in_threadgroup]], uint2 gid [[threadgroup_position_in_grid]]) {\n"
"  threadgroup float ta[KSTEP][64];\n"
"  threadgroup float tb[KSTEP][64];\n"
"  uint lx = lid.x, ly = lid.y, li = ly * 16 + lx;\n"
"  uint r0 = gid.y * 64, c0 = gid.x * 64;\n"
"  float acc[16];\n"
"  for (int i = 0; i < 16; i++) acc[i] = 0.0f;\n"
"  for (uint k0 = 0; k0 < n; k0 += KSTEP) {\n"
"    for (uint e = li; e < KSTEP * 64; e += 256) {\n"
"      uint kk = e % KSTEP, rr = e / KSTEP;\n"
"      ta[kk][rr] = A[(r0 + rr) * n + k0 + kk];\n"
"      uint cc = e & 63, kb = e >> 6;\n"
"      tb[kb][cc] = B[(k0 + kb) * n + c0 + cc];\n"
"    }\n"
"    threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"    for (uint k = 0; k < KSTEP; k++) {\n"
"      float av[4], bv[4];\n"
"      for (int i = 0; i < 4; i++) { av[i] = ta[k][ly * 4 + i]; bv[i] = tb[k][lx * 4 + i]; }\n"
"      for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) acc[i * 4 + j] += av[i] * bv[j];\n"
"    }\n"
"    threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"  }\n"
"  for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++)\n"
"    C[(r0 + ly * 4 + i) * n + c0 + lx * 4 + j] = acc[i * 4 + j];\n"
"}\n"
// simdgroup matrices: 4 simdgroups per threadgroup, 32x32 output each.
"kernel void mm_simd(device const float *A [[buffer(0)]], device const float *B [[buffer(1)]],\n"
"                    device float *C [[buffer(2)]], constant uint &n [[buffer(3)]],\n"
"                    uint2 tg [[threadgroup_position_in_grid]], uint sg [[simdgroup_index_in_threadgroup]]) {\n"
"  uint r0 = tg.y * 64 + (sg / 2) * 32, c0 = tg.x * 64 + (sg % 2) * 32;\n"
"  simdgroup_float8x8 acc[4][4];\n"
"  for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) acc[i][j] = make_filled_simdgroup_matrix<float, 8, 8>(0.0f);\n"
"  for (uint k = 0; k < n; k += 8) {\n"
"    simdgroup_float8x8 a[4], b[4];\n"
"    for (int i = 0; i < 4; i++) simdgroup_load(a[i], A + (r0 + 8 * i) * n + k, n);\n"
"    for (int j = 0; j < 4; j++) simdgroup_load(b[j], B + k * n + c0 + 8 * j, n);\n"
"    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++)\n"
"      simdgroup_multiply_accumulate(acc[i][j], a[i], b[j], acc[i][j]);\n"
"  }\n"
"  for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++)\n"
"    simdgroup_store(acc[i][j], C + (r0 + 8 * i) * n + c0 + 8 * j, n);\n"
"}\n"
// R live values per thread: the compiler's register count changes with R.
"kernel void regp(device float *o [[buffer(0)]], constant uint &iters [[buffer(1)]],\n"
"                 uint id [[thread_position_in_grid]]) {\n"
"  float x[R];\n"
"  for (int i = 0; i < R; i++) x[i] = float(id + i) * 1e-6f;\n"
"  for (uint t = 0; t < iters; t++)\n"
"    for (int i = 0; i < R; i++) x[i] = fma(x[i], 0.9999f, x[(i + 1) % R]);\n"
"  float s = 0.0f;\n"
"  for (int i = 0; i < R; i++) s += x[i];\n"
"  o[id] = s;\n"
"}\n"
// TW words of threadgroup memory per 256-thread group.
"kernel void tgm(device uint *o [[buffer(0)]], uint l [[thread_index_in_threadgroup]],\n"
"                uint g [[threadgroup_position_in_grid]]) {\n"
"  threadgroup uint t[TW];\n"
"  for (uint i = l; i < TW; i += 256) t[i] = i ^ g;\n"
"  threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"  o[g * 256 + l] = t[(l * 7) % TW];\n"
"}\n"
// ALU peak: 8 independent FMA chains, 8 rounds per iteration (128 flops).
"#define FM8 a0 = fma(a0, m, c); a1 = fma(a1, m, c); a2 = fma(a2, m, c); a3 = fma(a3, m, c); \\\n"
"            a4 = fma(a4, m, c); a5 = fma(a5, m, c); a6 = fma(a6, m, c); a7 = fma(a7, m, c);\n"
"kernel void alu(device float *o [[buffer(0)]], constant uint &iters [[buffer(1)]],\n"
"                uint id [[thread_position_in_grid]]) {\n"
"  float a0 = float(id) * 1e-6f, a1 = a0 + 1, a2 = a0 + 2, a3 = a0 + 3, a4 = a0 + 4, a5 = a0 + 5, a6 = a0 + 6, a7 = a0 + 7;\n"
"  const float m = 0.9999f, c = 0.0001f;\n"
"  for (uint t = 0; t < iters; t++) { FM8 FM8 FM8 FM8 FM8 FM8 FM8 FM8 }\n"
"  o[id] = a0 + a1 + a2 + a3 + a4 + a5 + a6 + a7;\n"
"}\n"
// Threadgroup loads at constant offsets and as float4: shows whether the
// hardware load has an immediate offset and how Apple encodes vector loads.
"kernel void shoff(device float *o [[buffer(0)]], uint l [[thread_index_in_threadgroup]]) {\n"
"  threadgroup float t[1024];\n"
"  threadgroup float4 *t4 = (threadgroup float4 *)t;\n"
"  for (uint i = l; i < 1024; i += 256) t[i] = float(i);\n"
"  threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"  float s = t[l + 1] + t[l + 5] * 2.0f + t[l + 64] * 3.0f + t[l + 700] * 4.0f;\n"
"  float4 v = t4[l / 4];\n"
"  float2 w = ((threadgroup float2 *)t)[l / 2 + 3];\n"
"  o[l] = s + v.x + v.y * 5.0f + v.z * 6.0f + v.w * 7.0f + w.x * 8.0f + w.y * 9.0f;\n"
"}\n"
// Render: a full-screen triangle, or the lower-left half (a diagonal edge
// for MSAA), and fragment shaders writing 1, 2 or 4 colour targets.
"struct VOut { float4 pos [[position]]; };\n"
"vertex VOut vfull(uint vid [[vertex_id]]) {\n"
"  float2 p[3] = { float2(-1, -1), float2(3, -1), float2(-1, 3) };\n"
"  VOut o; o.pos = float4(p[vid % 3], 0, 1); return o;\n"
"}\n"
"vertex VOut vhalf(uint vid [[vertex_id]]) {\n"
"  float2 p[3] = { float2(-1, -1), float2(1, -1), float2(-1, 2) };\n"
"  VOut o; o.pos = float4(p[vid % 3], 0, 1); return o;\n"
"}\n"
"constant float4 K0 = float4(0.25, 0.5, 0.75, 1.0);\n"
"constant float4 K1 = float4(1.0, 0.0, 0.5, 1.0);\n"
"constant float4 K2 = float4(0.0, 1.0, 0.0, 1.0);\n"
"constant float4 K3 = float4(0.125, 0.375, 0.625, 0.875);\n"
"fragment float4 f1(VOut in [[stage_in]]) { return K0; }\n"
"struct F2 { float4 c0 [[color(0)]]; float4 c1 [[color(1)]]; };\n"
"fragment F2 f2(VOut in [[stage_in]]) { F2 o; o.c0 = K0; o.c1 = K1; return o; }\n"
"struct F4 { float4 c0 [[color(0)]]; float4 c1 [[color(1)]]; float4 c2 [[color(2)]]; float4 c3 [[color(3)]]; };\n"
"fragment F4 f4(VOut in [[stage_in]]) { F4 o; o.c0 = K0; o.c1 = K1; o.c2 = K2; o.c3 = K3; return o; }\n"
// zrender (run R): the lower-left half at depth 0.25, a full-screen triangle
// at depth 0.5, and a second colour.
"vertex VOut vhalfz(uint vid [[vertex_id]]) {\n"
"  float2 p[3] = { float2(-1, -1), float2(1, -1), float2(-1, 2) };\n"
"  VOut o; o.pos = float4(p[vid % 3], 0.25, 1); return o;\n"
"}\n"
"vertex VOut vfullz(uint vid [[vertex_id]]) {\n"
"  float2 p[3] = { float2(-1, -1), float2(3, -1), float2(-1, 3) };\n"
"  VOut o; o.pos = float4(p[vid % 3], 0.5, 1); return o;\n"
"}\n"
"fragment float4 f1b(VOut in [[stage_in]]) { return K1; }\n"
// rheavy (run S): a dependent FMA chain of `it` steps per vertex or pixel,
// so one pass takes ~200 ms of GPU time and passes queue under the hypervisor.
// The vertex draw has RH_VERTS vertices so the work runs in parallel; all
// but the first triangle collapse to a point and are culled.
"vertex VOut vheavy(uint vid [[vertex_id]], constant uint &it [[buffer(0)]]) {\n"
"  float2 p[3] = { float2(-1, -1), float2(3, -1), float2(-1, 3) };\n"
"  float x = float(vid) * 1e-7f;\n"
"  for (uint i = 0; i < it; i++) x = fma(x, 0.9999999f, 1e-7f);\n"
"  VOut o; o.pos = float4(vid < 3 ? p[vid] : float2(0), 0, 1.0f + x * 1e-20f); return o;\n"
"}\n"
"fragment float4 fheavy(VOut in [[stage_in]], constant uint &it [[buffer(0)]]) {\n"
"  float x = in.pos.x * 1e-7f;\n"
"  for (uint i = 0; i < it; i++) x = fma(x, 0.9999999f, 1e-7f);\n"
"  return K0 + x * 1e-20f;\n"
"}\n";


// Run T (Linux OpenCL work): the G15 encodings of per-lane SIMD shuffles,
// SIMD reductions and threadgroup atomics. in[0..63] values, in[64..127]
// per-lane indices, in[200] a runtime mask/delta, in[201] a lane.
// Each run T kernel compiles on its own, so a builtin this macOS lacks
// only drops that kernel.
static NSString *const kSourceTHeader = @
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"#define SGARGS device uint *out [[buffer(0)]], device const uint *in [[buffer(1)]], \\\n"
"  uint lane [[thread_index_in_simdgroup]], uint gid [[thread_position_in_grid]], \\\n"
"  uint tid [[thread_index_in_threadgroup]]\n";
typedef struct { const char *name, *source; } TKernel;
static const TKernel kTKernels[] = {
   {"sg_shuffle",
"kernel void sg_shuffle(SGARGS) { out[gid] = simd_shuffle(in[gid], (ushort)(in[64 + gid] & 31)); }\n"},
   {"sg_shuffle_xor",
"kernel void sg_shuffle_xor(SGARGS) { out[gid] = simd_shuffle_xor(in[gid], (ushort)in[200]); }\n"},
   {"sg_shuffle_xor_c",
"kernel void sg_shuffle_xor_c(SGARGS) { out[gid] = simd_shuffle_xor(in[gid], (ushort)1); }\n"},
   {"sg_shuffle_down",
"kernel void sg_shuffle_down(SGARGS) { out[gid] = simd_shuffle_down(in[gid], (ushort)in[200]); }\n"},
   {"sg_shuffle_up",
"kernel void sg_shuffle_up(SGARGS) { out[gid] = simd_shuffle_up(in[gid], (ushort)in[200]); }\n"},
   {"sg_shuffle_rotate",
"kernel void sg_shuffle_rotate(SGARGS) { out[gid] = simd_shuffle_rotate_down(in[gid], (ushort)in[200]); }\n"},
   {"sg_broadcast",
"kernel void sg_broadcast(SGARGS) { out[gid] = simd_broadcast(in[gid], (ushort)in[201]); }\n"},
   {"sg_broadcast_first",
"kernel void sg_broadcast_first(SGARGS) { out[gid] = simd_broadcast_first(in[gid]); }\n"},
   {"sg_sum_f",
"kernel void sg_sum_f(SGARGS) { out[gid] = as_type<uint>(simd_sum(as_type<float>(in[gid]))); }\n"},
   {"sg_sum_i",
"kernel void sg_sum_i(SGARGS) { out[gid] = (uint)simd_sum((int)in[gid]); }\n"},
   {"sg_max_f",
"kernel void sg_max_f(SGARGS) { out[gid] = as_type<uint>(simd_max(as_type<float>(in[gid]))); }\n"},
   {"sg_min_u",
"kernel void sg_min_u(SGARGS) { out[gid] = simd_min(in[gid]); }\n"},
   {"sg_prefix_f",
"kernel void sg_prefix_f(SGARGS) { out[gid] = as_type<uint>(simd_prefix_exclusive_sum(as_type<float>(in[gid]))); }\n"},
   {"sg_sum_partial",
"kernel void sg_sum_partial(SGARGS) { if (lane < in[200]) out[gid] = as_type<uint>(simd_sum(as_type<float>(in[gid]))); }\n"},
   {"sg_quad_shuffle",
"kernel void sg_quad_shuffle(SGARGS) { out[gid] = quad_shuffle(in[gid], (ushort)(in[64 + gid] & 3)); }\n"},
   {"sg_quad_xor",
"kernel void sg_quad_xor(SGARGS) { out[gid] = quad_shuffle_xor(in[gid], (ushort)1); }\n"},
   {"tg_atomic_add",
"kernel void tg_atomic_add(SGARGS) {\n"
"  threadgroup atomic_uint c;\n"
"  if (tid == 0) atomic_store_explicit(&c, 100u, memory_order_relaxed);\n"
"  threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"  atomic_fetch_add_explicit(&c, 1u, memory_order_relaxed);\n"
"  threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"  out[gid] = atomic_load_explicit(&c, memory_order_relaxed);\n"
"}\n"},
   {"tg_atomic_add_ret",
"kernel void tg_atomic_add_ret(SGARGS) {\n"
"  threadgroup atomic_uint c;\n"
"  if (tid == 0) atomic_store_explicit(&c, 0u, memory_order_relaxed);\n"
"  threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"  out[gid] = atomic_fetch_add_explicit(&c, in[gid], memory_order_relaxed);\n"
"}\n"},
   {"tg_atomic_ops",
"kernel void tg_atomic_ops(SGARGS) {\n"
"  threadgroup atomic_uint a[6]; threadgroup atomic_int m[2];\n"
"  if (tid < 6) atomic_store_explicit(&a[tid], tid == 2 ? 0xffffffffu : 7u, memory_order_relaxed);\n"
"  if (tid < 2) atomic_store_explicit(&m[tid], 7, memory_order_relaxed);\n"
"  threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"  uint v = in[gid];\n"
"  uint r0 = atomic_fetch_min_explicit(&a[0], v, memory_order_relaxed);\n"
"  uint r1 = atomic_fetch_max_explicit(&a[1], v, memory_order_relaxed);\n"
"  uint r2 = atomic_fetch_and_explicit(&a[2], v | 0xffff0000u, memory_order_relaxed);\n"
"  uint r3 = atomic_fetch_or_explicit(&a[3], v, memory_order_relaxed);\n"
"  uint r4 = atomic_fetch_xor_explicit(&a[4], v, memory_order_relaxed);\n"
"  uint r5 = atomic_exchange_explicit(&a[5], v, memory_order_relaxed);\n"
"  int r6 = atomic_fetch_min_explicit(&m[0], (int)v - 32, memory_order_relaxed);\n"
"  int r7 = atomic_fetch_max_explicit(&m[1], (int)v - 32, memory_order_relaxed);\n"
"  threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"  out[gid] = r0 + r1 + r2 + r3 + r4 + r5 + (uint)r6 + (uint)r7;\n"
"  if (tid < 6) out[64 + tid] = atomic_load_explicit(&a[tid], memory_order_relaxed);\n"
"  if (tid < 2) out[70 + tid] = (uint)atomic_load_explicit(&m[tid], memory_order_relaxed);\n"
"}\n"},
   {"tg_atomic_cas",
"kernel void tg_atomic_cas(SGARGS) {\n"
"  threadgroup atomic_uint c;\n"
"  if (tid == 0) atomic_store_explicit(&c, 0u, memory_order_relaxed);\n"
"  threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"  uint expected = tid;\n"
"  bool ok = atomic_compare_exchange_weak_explicit(&c, &expected, tid + 1, memory_order_relaxed, memory_order_relaxed);\n"
"  threadgroup_barrier(mem_flags::mem_threadgroup);\n"
"  out[gid] = (ok ? 1000u : 0u) + expected;\n"
"  if (tid == 0) out[64] = atomic_load_explicit(&c, memory_order_relaxed);\n"
"}\n"},
};
#define NTKERNELS (sizeof(kTKernels) / sizeof(kTKernels[0]))

typedef struct {
   const char *name, *function, *macros;  // macros: "K=V,K=V"
} KernelSpec;

static const KernelSpec kKernels[] = {
   {"mm_tile_k32", "mm_tile", "KSTEP=32"},
   {"mm_tile_k16", "mm_tile", "KSTEP=16"},
   {"mm_simd",     "mm_simd", ""},
   {"alu",         "alu",     ""},
   {"regp_8",      "regp",    "R=8"},
   {"regp_32",     "regp",    "R=32"},
   {"regp_64",     "regp",    "R=64"},
   {"regp_96",     "regp",    "R=96"},
   {"regp_128",    "regp",    "R=128"},
   {"tgm_1k",      "tgm",     "TW=256"},
   {"tgm_4k",      "tgm",     "TW=1024"},
   {"tgm_8k",      "tgm",     "TW=2048"},
   {"tgm_16k",     "tgm",     "TW=4096"},
   {"tgm_32k",     "tgm",     "TW=8192"},
   {"shoff",       "shoff",   ""},
};
#define NKERNELS (sizeof(kKernels) / sizeof(kKernels[0]))

static id<MTLDevice> gDev;
static id<MTLCommandQueue> gQueue;
static id<MTLFunction> gFn[NKERNELS];
static id<MTLComputePipelineState> gPso[NKERNELS];
static id<MTLComputePipelineState> gTPso[NTKERNELS];
static id<MTLFunction> gTFn[NTKERNELS];

// Run T kernels compile one by one; a failure only drops that kernel.
static void compile_t(void)
{
   for (unsigned i = 0; i < NTKERNELS; i++) {
      NSError *err = nil;
      NSString *src = [kSourceTHeader stringByAppendingString:
                          [NSString stringWithUTF8String:kTKernels[i].source]];
      id<MTLLibrary> lib = [gDev newLibraryWithSource:src options:[MTLCompileOptions new] error:&err];
      if (!lib) {
         printf("TCOMPILE %s: %s\n", kTKernels[i].name, err.description.UTF8String);
         continue;
      }
      gTFn[i] = [lib newFunctionWithName:[NSString stringWithUTF8String:kTKernels[i].name]];
      gTPso[i] = gTFn[i] ? [gDev newComputePipelineStateWithFunction:gTFn[i] error:&err] : nil;
      if (!gTPso[i])
         printf("TPIPELINE %s: %s\n", kTKernels[i].name,
                err ? err.description.UTF8String : "no function");
   }
}

static int find_kernel(const char *name)
{
   for (unsigned i = 0; i < NKERNELS; i++)
      if (!strcmp(kKernels[i].name, name))
         return (int)i;
   fprintf(stderr, "no kernel %s\n", name);
   exit(2);
}

static void build_all(void)
{
   for (unsigned i = 0; i < NKERNELS; i++) {
      MTLCompileOptions *opt = [MTLCompileOptions new];
      NSMutableDictionary *macros = [NSMutableDictionary new];
      NSString *m = [NSString stringWithUTF8String:kKernels[i].macros];
      for (NSString *kv in [m componentsSeparatedByString:@","]) {
         NSArray *p = [kv componentsSeparatedByString:@"="];
         if (p.count == 2)
            macros[p[0]] = @([p[1] intValue]);
      }
      opt.preprocessorMacros = macros;
      NSError *err = nil;
      id<MTLLibrary> lib = [gDev newLibraryWithSource:kSource options:opt error:&err];
      if (!lib) { fprintf(stderr, "compile %s: %s\n", kKernels[i].name, err.description.UTF8String); exit(1); }
      gFn[i] = [lib newFunctionWithName:[NSString stringWithUTF8String:kKernels[i].function]];
      gPso[i] = [gDev newComputePipelineStateWithFunction:gFn[i] error:&err];
      if (!gPso[i]) { fprintf(stderr, "pipeline %s: %s\n", kKernels[i].name, err.description.UTF8String); exit(1); }
   }
}

static void print_info(void)
{
   for (unsigned i = 0; i < NKERNELS; i++)
      printf("INFO %-12s maxThreadsPerThreadgroup=%lu simdWidth=%lu staticTgMem=%lu\n",
             kKernels[i].name, (unsigned long)gPso[i].maxTotalThreadsPerThreadgroup,
             (unsigned long)gPso[i].threadExecutionWidth,
             (unsigned long)gPso[i].staticThreadgroupMemoryLength);
}

static id<MTLBuffer> buf(size_t bytes)
{
   return [gDev newBufferWithLength:bytes options:MTLResourceStorageModeShared];
}

static double gpu_ms(id<MTLCommandBuffer> cb)
{
   return (cb.GPUEndTime - cb.GPUStartTime) * 1e3;
}

// One command buffer with `reps` dispatches; returns GPU ms for all of them.
static double dispatch(int k, MTLSize groups, MTLSize threads, NSArray<id<MTLBuffer>> *bufs,
                       const void *bytes, size_t nbytes, unsigned bytes_index, unsigned reps)
{
   id<MTLCommandBuffer> cb = [gQueue commandBuffer];
   id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
   [enc setComputePipelineState:gPso[k]];
   for (NSUInteger i = 0; i < bufs.count; i++)
      [enc setBuffer:bufs[i] offset:0 atIndex:i];
   if (bytes)
      [enc setBytes:bytes length:nbytes atIndex:bytes_index];
   for (unsigned r = 0; r < reps; r++)
      [enc dispatchThreadgroups:groups threadsPerThreadgroup:threads];
   [enc endEncoding];
   [cb commit];
   [cb waitUntilCompleted];
   if (cb.error)
      printf("  command buffer error: %s\n", cb.error.description.UTF8String);
   return gpu_ms(cb);
}

static void fill(id<MTLBuffer> a, id<MTLBuffer> b, unsigned n)
{
   float *pa = a.contents, *pb = b.contents;
   for (size_t i = 0; i < (size_t)n * n; i++) {
      pa[i] = (float)((i * 7) % 11) - 5.0f;
      pb[i] = (float)((i * 13) % 7) * 0.25f;
   }
}

static unsigned check(id<MTLBuffer> a, id<MTLBuffer> b, id<MTLBuffer> c, unsigned n)
{
   const float *pa = a.contents, *pb = b.contents, *pc = c.contents;
   unsigned bad = 0;
   for (unsigned s = 0; s < 256; s++) {
      unsigned r = (s * 2654435761u) % n, q = (s * 40503u + 17) % n;
      double want = 0;
      for (unsigned k = 0; k < n; k++)
         want += (double)pa[r * n + k] * pb[k * n + q];
      if (fabs(pc[r * n + q] - want) > 1e-3 * fmax(1.0, fabs(want)))
         bad++;
   }
   return bad;
}

static void matmul_one(const char *name, unsigned n, unsigned reps)
{
   int k = find_kernel(name);
   id<MTLBuffer> a = buf((size_t)n * n * 4), b = buf((size_t)n * n * 4), c = buf((size_t)n * n * 4);
   fill(a, b, n);
   bool simd = !strcmp(name, "mm_simd");
   MTLSize groups = MTLSizeMake(n / 64, n / 64, 1);
   MTLSize threads = simd ? MTLSizeMake(128, 1, 1) : MTLSizeMake(16, 16, 1);
   dispatch(k, groups, threads, @[a, b, c], &n, 4, 3, 1); // warm-up
   double ms = dispatch(k, groups, threads, @[a, b, c], &n, 4, 3, reps);
   unsigned bad = check(a, b, c, n);
   printf("%s: %s N=%u, %u runs: %.2f ms each, %.1f GFLOPS, %u wrong of 256\n",
          bad ? "FAIL" : "PASS", name, n, reps, ms / reps,
          2.0 * n * n * n * reps / (ms * 1e-3) * 1e-9, bad);
}

static void mps_one(unsigned n, unsigned reps)
{
   id<MTLBuffer> a = buf((size_t)n * n * 4), b = buf((size_t)n * n * 4), c = buf((size_t)n * n * 4);
   fill(a, b, n);
   MPSMatrixDescriptor *d = [MPSMatrixDescriptor matrixDescriptorWithRows:n columns:n
                                                                 rowBytes:n * 4
                                                                 dataType:MPSDataTypeFloat32];
   MPSMatrix *ma = [[MPSMatrix alloc] initWithBuffer:a descriptor:d];
   MPSMatrix *mb = [[MPSMatrix alloc] initWithBuffer:b descriptor:d];
   MPSMatrix *mc = [[MPSMatrix alloc] initWithBuffer:c descriptor:d];
   MPSMatrixMultiplication *mm = [[MPSMatrixMultiplication alloc] initWithDevice:gDev
      transposeLeft:NO transposeRight:NO resultRows:n resultColumns:n interiorColumns:n
      alpha:1.0 beta:0.0];
   double ms = 0;
   for (int pass = 0; pass < 2; pass++) { // pass 0 = warm-up
      id<MTLCommandBuffer> cb = [gQueue commandBuffer];
      for (unsigned r = 0; r < (pass ? reps : 1); r++)
         [mm encodeToCommandBuffer:cb leftMatrix:ma rightMatrix:mb resultMatrix:mc];
      [cb commit];
      [cb waitUntilCompleted];
      ms = gpu_ms(cb);
   }
   unsigned bad = check(a, b, c, n);
   printf("%s: mps N=%u, %u runs: %.2f ms each, %.1f GFLOPS, %u wrong of 256\n",
          bad ? "FAIL" : "PASS", n, reps, ms / reps,
          2.0 * n * n * n * reps / (ms * 1e-3) * 1e-9, bad);
}

static void alu_one(unsigned groups, unsigned iters, unsigned reps)
{
   int k = find_kernel("alu");
   id<MTLBuffer> o = buf((size_t)groups * 256 * 4);
   dispatch(k, MTLSizeMake(groups, 1, 1), MTLSizeMake(256, 1, 1), @[o], &iters, 4, 1, 1);
   double ms = dispatch(k, MTLSizeMake(groups, 1, 1), MTLSizeMake(256, 1, 1), @[o], &iters, 4, 1, reps);
   printf("TIME: alu %u x 256 x %u iters, %u runs: %.3f ms each, %.1f GFLOPS\n", groups, iters, reps,
          ms / reps, 128.0 * groups * 256 * iters * reps / (ms * 1e-3) * 1e-9);
}

static void regp_one(const char *name, unsigned groups, unsigned iters)
{
   int k = find_kernel(name);
   id<MTLBuffer> o = buf((size_t)groups * 256 * 4);
   dispatch(k, MTLSizeMake(groups, 1, 1), MTLSizeMake(256, 1, 1), @[o], &iters, 4, 1, 1);
   double ms = dispatch(k, MTLSizeMake(groups, 1, 1), MTLSizeMake(256, 1, 1), @[o], &iters, 4, 1, 3);
   printf("TIME: %s %u x 256 x %u iters: %.3f ms each (maxThreadsPerThreadgroup %lu)\n", name, groups,
          iters, ms / 3, (unsigned long)gPso[k].maxTotalThreadsPerThreadgroup);
}

static void tgm_one(const char *name, unsigned groups)
{
   int k = find_kernel(name);
   id<MTLBuffer> o = buf((size_t)groups * 256 * 4);
   dispatch(k, MTLSizeMake(groups, 1, 1), MTLSizeMake(256, 1, 1), @[o], NULL, 0, 0, 1);
   double ms = dispatch(k, MTLSizeMake(groups, 1, 1), MTLSizeMake(256, 1, 1), @[o], NULL, 0, 0, 5);
   printf("TIME: %s %u groups: %.3f ms each\n", name, groups, ms / 5);
}

static void shoff_one(void)
{
   int k = find_kernel("shoff");
   id<MTLBuffer> o = buf(256 * 4);
   dispatch(k, MTLSizeMake(1, 1, 1), MTLSizeMake(256, 1, 1), @[o], NULL, 0, 0, 1);
   const float *p = o.contents;
   unsigned bad = 0;
   for (unsigned l = 0; l < 256; l++) {
      unsigned b4 = (l / 4) * 4, b2 = (l / 2 + 3) * 2;
      float want = (l + 1) + (l + 5) * 2.0f + (l + 64) * 3.0f + (l + 700) * 4.0f +
                   b4 + (b4 + 1) * 5.0f + (b4 + 2) * 6.0f + (b4 + 3) * 7.0f + b2 * 8.0f + (b2 + 1) * 9.0f;
      bad += p[l] != want;
   }
   printf("%s: shoff, %u wrong of 256\n", bad ? "FAIL" : "PASS", bad);
}

// Run T: one SIMD / threadgroup-atomic kernel on one 64-thread threadgroup.
static void sg_one(unsigned t)
{
   const char *name = kTKernels[t].name;
   if (!gTPso[t]) {
      printf("SG %-18s not compiled\n", name);
      return;
   }
   id<MTLBuffer> o = buf(256 * 4), in = buf(256 * 4);
   unsigned *pi = in.contents, *po = o.contents;
   bool fl = strstr(name, "_f") != NULL || !strcmp(name, "sg_sum_partial");
   for (unsigned i = 0; i < 64; i++) {
      float f = (float)(i + 1);
      pi[i] = fl ? *(unsigned *)&f : i * 3 + 1;
      pi[64 + i] = (i * 7) & 31;
   }
   pi[200] = !strcmp(name, "sg_sum_partial") ? 20 : 1;
   pi[201] = 5;
   for (unsigned i = 0; i < 256; i++)
      po[i] = 0xdeadbeef;
   id<MTLCommandBuffer> cb = [gQueue commandBuffer];
   id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
   [enc setComputePipelineState:gTPso[t]];
   [enc setBuffer:o offset:0 atIndex:0];
   [enc setBuffer:in offset:0 atIndex:1];
   [enc dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
   [enc endEncoding];
   [cb commit];
   [cb waitUntilCompleted];
   printf("SG %-18s", name);
   for (unsigned i = 0; i < 8; i++) {
      if (fl)
         printf(" %g", *(float *)&po[i]);
      else
         printf(" %u", po[i]);
   }
   printf(" | 32..35:");
   for (unsigned i = 32; i < 36; i++) {
      if (fl)
         printf(" %g", *(float *)&po[i]);
      else
         printf(" %u", po[i]);
   }
   if (!strncmp(name, "tg_", 3)) {
      printf(" | 64..71:");
      for (unsigned i = 64; i < 72; i++)
         printf(" %u", po[i]);
   }
   printf("\n");
}

static void sg_all(void)
{
   for (unsigned t = 0; t < NTKERNELS; t++)
      sg_one(t);
}

static void bench(void)
{
   print_info();
   alu_one(2560, 256, 5);
   alu_one(2560, 256, 5);
   matmul_one("mm_tile_k32", 2048, 5);
   matmul_one("mm_tile_k16", 2048, 5);
   matmul_one("mm_simd", 2048, 5);
   mps_one(2048, 5);
   matmul_one("mm_tile_k32", 1024, 5);
   matmul_one("mm_simd", 1024, 5);
   mps_one(1024, 5);
   matmul_one("mm_simd", 4096, 3);
   mps_one(4096, 3);
   const char *regs[] = {"regp_8", "regp_32", "regp_64", "regp_96", "regp_128"};
   for (int i = 0; i < 5; i++)
      regp_one(regs[i], 4096, 64);
   const char *tgs[] = {"tgm_1k", "tgm_4k", "tgm_8k", "tgm_16k", "tgm_32k"};
   for (int i = 0; i < 5; i++)
      tgm_one(tgs[i], 16384);
   shoff_one();
}

static void archive(const char *dir)
{
   for (unsigned i = 0; i < NKERNELS; i++) {
      NSError *err = nil;
      MTLBinaryArchiveDescriptor *d = [MTLBinaryArchiveDescriptor new];
      id<MTLBinaryArchive> ar = [gDev newBinaryArchiveWithDescriptor:d error:&err];
      MTLComputePipelineDescriptor *pd = [MTLComputePipelineDescriptor new];
      pd.computeFunction = gFn[i];
      if (![ar addComputePipelineFunctionsWithDescriptor:pd error:&err]) {
         printf("ARCHIVE %s: add failed: %s\n", kKernels[i].name, err.description.UTF8String);
         continue;
      }
      NSString *path = [NSString stringWithFormat:@"%s/%s.metallib-archive", dir, kKernels[i].name];
      if (![ar serializeToURL:[NSURL fileURLWithPath:path] error:&err])
         printf("ARCHIVE %s: serialize failed: %s\n", kKernels[i].name, err.description.UTF8String);
      else
         printf("ARCHIVE %s -> %s\n", kKernels[i].name, path.UTF8String);
   }
   for (unsigned t = 0; t < NTKERNELS; t++) {
      if (!gTFn[t])
         continue;
      NSError *err = nil;
      MTLBinaryArchiveDescriptor *d = [MTLBinaryArchiveDescriptor new];
      id<MTLBinaryArchive> ar = [gDev newBinaryArchiveWithDescriptor:d error:&err];
      MTLComputePipelineDescriptor *pd = [MTLComputePipelineDescriptor new];
      pd.computeFunction = gTFn[t];
      NSString *path = [NSString stringWithFormat:@"%s/%s.metallib-archive", dir, kTKernels[t].name];
      if (![ar addComputePipelineFunctionsWithDescriptor:pd error:&err] ||
          ![ar serializeToURL:[NSURL fileURLWithPath:path] error:&err])
         printf("ARCHIVE %s: failed: %s\n", kTKernels[t].name, err.description.UTF8String);
      else
         printf("ARCHIVE %s -> %s\n", kTKernels[t].name, path.UTF8String);
   }
}

static void mark(const char *what)
{
   struct timespec t;
   clock_gettime(CLOCK_REALTIME, &t);
   printf("MARK %s %ld.%03ld\n", what, (long)t.tv_sec, t.tv_nsec / 1000000);
   fflush(stdout);
}

// Each kernel once, small, with gaps, so each compute kick in the trace maps
// to one kernel. Order: the table order, then MPS.
static void trace(void)
{
   print_info();
   fflush(stdout);
   sleep(3);
   for (unsigned i = 0; i < NKERNELS; i++) {
      const char *name = kKernels[i].name;
      mark(name);
      if (!strncmp(name, "mm_", 3))
         matmul_one(name, 256, 1);
      else if (!strcmp(name, "alu"))
         alu_one(1, 4, 1);
      else if (!strncmp(name, "regp_", 5))
         regp_one(name, 1, 4);
      else if (!strncmp(name, "tgm_", 4))
         tgm_one(name, 1);
      else
         shoff_one();
      fflush(stdout);
      sleep(3);
   }
   mark("mps");
   mps_one(256, 1);
   mark("end");
}

// ---- render configurations (TRACE.md run Q, phase 2) ----
typedef struct {
   const char *name;
   unsigned targets, samples;
   MTLPixelFormat fmt[4];
} RenderSpec;

#define RGBA8 MTLPixelFormatRGBA8Unorm
#define RGBA16F MTLPixelFormatRGBA16Float
static const RenderSpec kRenders[] = {
   {"r_rgba8",          1, 1, {RGBA8}},
   {"r_rgba16f",        1, 1, {RGBA16F}},
   {"r_rgba8_x2",       2, 1, {RGBA8, RGBA8}},
   {"r_rgba8_x4",       4, 1, {RGBA8, RGBA8, RGBA8, RGBA8}},
   {"r_rgba8_rgba16f",  2, 1, {RGBA8, RGBA16F}},
   {"r_rgba16f_x4",     4, 1, {RGBA16F, RGBA16F, RGBA16F, RGBA16F}},
   {"r_rgba8_msaa2",    1, 2, {RGBA8}},
   {"r_rgba8_msaa4",    1, 4, {RGBA8}},
   {"r_rgba16f_msaa4",  1, 4, {RGBA16F}},
   {"r_rgba8_x2_msaa4", 2, 4, {RGBA8, RGBA8}},
};
#define NRENDERS (sizeof(kRenders) / sizeof(kRenders[0]))
static const float kColors[4][4] = {
   {0.25f, 0.5f, 0.75f, 1.0f}, {1.0f, 0.0f, 0.5f, 1.0f},
   {0.0f, 1.0f, 0.0f, 1.0f}, {0.125f, 0.375f, 0.625f, 0.875f},
};
#define RSIZE 256

static id<MTLLibrary> gRenderLib;

static MTLRenderPipelineDescriptor *render_desc(const RenderSpec *r)
{
   if (!gRenderLib) {
      NSError *err = nil;
      gRenderLib = [gDev newLibraryWithSource:kSource options:[MTLCompileOptions new] error:&err];
      if (!gRenderLib) { fprintf(stderr, "render compile: %s\n", err.description.UTF8String); exit(1); }
   }
   MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
   d.vertexFunction = [gRenderLib newFunctionWithName:r->samples > 1 ? @"vhalf" : @"vfull"];
   d.fragmentFunction = [gRenderLib newFunctionWithName:
      r->targets == 1 ? @"f1" : r->targets == 2 ? @"f2" : @"f4"];
   d.rasterSampleCount = r->samples;
   for (unsigned t = 0; t < r->targets; t++)
      d.colorAttachments[t].pixelFormat = r->fmt[t];
   return d;
}

// Whole texture as floats, RGBA per pixel.
static void read_tex(id<MTLTexture> tex, MTLPixelFormat fmt, float *rgba)
{
   if (fmt == RGBA8) {
      uint8_t *px = malloc(RSIZE * RSIZE * 4);
      [tex getBytes:px bytesPerRow:RSIZE * 4 fromRegion:MTLRegionMake2D(0, 0, RSIZE, RSIZE) mipmapLevel:0];
      for (unsigned i = 0; i < RSIZE * RSIZE * 4; i++) rgba[i] = px[i] / 255.0f;
      free(px);
   } else {
      __fp16 *px = malloc(RSIZE * RSIZE * 8);
      [tex getBytes:px bytesPerRow:RSIZE * 8 fromRegion:MTLRegionMake2D(0, 0, RSIZE, RSIZE) mipmapLevel:0];
      for (unsigned i = 0; i < RSIZE * RSIZE * 4; i++) rgba[i] = (float)px[i];
      free(px);
   }
}

static void render_one(const RenderSpec *r)
{
   NSError *err = nil;
   id<MTLRenderPipelineState> pso = [gDev newRenderPipelineStateWithDescriptor:render_desc(r) error:&err];
   if (!pso) { printf("FAIL: %s pipeline: %s\n", r->name, err.description.UTF8String); return; }
   MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
   id<MTLTexture> out[4];
   for (unsigned t = 0; t < r->targets; t++) {
      MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:r->fmt[t]
         width:RSIZE height:RSIZE mipmapped:NO];
      td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
      td.storageMode = MTLStorageModeShared;
      out[t] = [gDev newTextureWithDescriptor:td];
      pass.colorAttachments[t].clearColor = MTLClearColorMake(0, 0, 0, 0);
      pass.colorAttachments[t].loadAction = MTLLoadActionClear;
      if (r->samples > 1) {
         MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:r->fmt[t]
            width:RSIZE height:RSIZE mipmapped:NO];
         md.textureType = MTLTextureType2DMultisample;
         md.sampleCount = r->samples;
         md.usage = MTLTextureUsageRenderTarget;
         md.storageMode = MTLStorageModePrivate;
         pass.colorAttachments[t].texture = [gDev newTextureWithDescriptor:md];
         pass.colorAttachments[t].resolveTexture = out[t];
         pass.colorAttachments[t].storeAction = MTLStoreActionMultisampleResolve;
      } else {
         pass.colorAttachments[t].texture = out[t];
         pass.colorAttachments[t].storeAction = MTLStoreActionStore;
      }
   }
   id<MTLCommandBuffer> cb = [gQueue commandBuffer];
   id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
   [enc setRenderPipelineState:pso];
   [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
   [enc endEncoding];
   [cb commit];
   [cb waitUntilCompleted];
   if (cb.error)
      printf("  command buffer error: %s\n", cb.error.description.UTF8String);

   // Every pixel must be the target colour times its coverage f (taken
   // from alpha; cleared pixels are 0). Full-screen passes: every pixel full.
   // MSAA passes draw a triangle with a slanted edge: there must be full,
   // empty and partially covered pixels (proof of several samples).
   unsigned bad = 0, full = 0, empty = 0, partial = 0;
   float *rgba = malloc(RSIZE * RSIZE * 16);
   for (unsigned t = 0; t < r->targets; t++) {
      const float *k = kColors[r->targets == 1 ? 0 : t];
      float tol = r->fmt[t] == RGBA8 ? 2.5f / 255 : 2e-3f;
      read_tex(out[t], r->fmt[t], rgba);
      for (unsigned i = 0; i < RSIZE * RSIZE; i++) {
         const float *g = rgba + 4 * i;
         float f = g[3] / k[3];
         bool ok = true;
         for (unsigned c = 0; c < 4; c++)
            ok &= fabsf(g[c] - k[c] * f) <= tol;
         if (!ok) { bad++; continue; }
         if (f > 1 - tol) full++;
         else if (f < tol) empty++;
         else partial++;
      }
   }
   free(rgba);
   unsigned px = RSIZE * RSIZE * r->targets;
   bool ok = !bad && (r->samples == 1 ? full == px : full && empty && partial);
   printf("%s: render %s, %u targets, %u samples: %u full, %u empty, %u partial, %u wrong pixels\n",
          ok ? "PASS" : "FAIL", r->name, r->targets, r->samples, full, empty, partial, bad);
}

static void render_all(void)
{
   sleep(3);
   for (unsigned i = 0; i < NRENDERS; i++) {
      mark(kRenders[i].name);
      render_one(&kRenders[i]);
      fflush(stdout);
      sleep(3);
   }
   mark("end");
}

static void render_archive(const char *dir)
{
   for (unsigned i = 0; i < NRENDERS; i++) {
      NSError *err = nil;
      id<MTLBinaryArchive> ar = [gDev newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:&err];
      if (![ar addRenderPipelineFunctionsWithDescriptor:render_desc(&kRenders[i]) error:&err]) {
         printf("ARCHIVE %s: add failed: %s\n", kRenders[i].name, err.description.UTF8String);
         continue;
      }
      NSString *path = [NSString stringWithFormat:@"%s/%s.metallib-archive", dir, kRenders[i].name];
      if (![ar serializeToURL:[NSURL fileURLWithPath:path] error:&err])
         printf("ARCHIVE %s: serialize failed: %s\n", kRenders[i].name, err.description.UTF8String);
      else
         printf("ARCHIVE %s -> %s\n", kRenders[i].name, path.UTF8String);
   }
}

// ---- multisampled depth / stencil (TRACE.md run R) ----
// Pass 1 clears colour (0) and depth (1.0) / stencil (0), draws the
// lower-left half at depth 0.25 in K0 (stencil: writes 1 there) and stores
// colour and depth/stencil (the multisampled attachments) plus the colour
// resolve. Pass 2 loads them all and draws a full-screen triangle at depth
// 0.5 in K1 with depth test LESS (stencil: test NOT_EQUAL 1), so K1 only
// lands outside the first triangle if the depth/stencil samples survived.
// The one-pass variants: depth discarded at the end (DontCare, as apps do),
// and depth resolved (sample 0) into a single-sample texture.
typedef enum { Z_TWO_PASS, Z_DISCARD, Z_RESOLVE } ZMode;
typedef struct {
   const char *name;
   unsigned samples;
   MTLPixelFormat zfmt;
   bool depth, stencil; // which test pass 2 uses / which planes exist
   ZMode mode;
} ZSpec;

#define D32F MTLPixelFormatDepth32Float
static const ZSpec kZRenders[] = {
   {"z_d32f",            1, D32F, true, false, Z_TWO_PASS},
   {"z_d32f_msaa4",      4, D32F, true, false, Z_TWO_PASS},
   {"z_d32f_msaa2",      2, D32F, true, false, Z_TWO_PASS},
   {"z_d16_msaa4",       4, MTLPixelFormatDepth16Unorm, true, false, Z_TWO_PASS},
   {"z_d32fs8_msaa4",    4, MTLPixelFormatDepth32Float_Stencil8, true, true, Z_TWO_PASS},
   {"z_s8_msaa4",        4, MTLPixelFormatStencil8, false, true, Z_TWO_PASS},
   {"z_d32f_msaa4_discard", 4, D32F, true, false, Z_DISCARD},
   {"z_d32f_msaa4_resolve", 4, D32F, true, false, Z_RESOLVE},
};
#define NZRENDERS (sizeof(kZRenders) / sizeof(kZRenders[0]))

static bool z_has_depth(MTLPixelFormat f) { return f != MTLPixelFormatStencil8; }
static bool z_has_stencil(MTLPixelFormat f)
{
   return f == MTLPixelFormatStencil8 || f == MTLPixelFormatDepth32Float_Stencil8;
}

static MTLRenderPipelineDescriptor *z_desc(const ZSpec *z, bool second)
{
   if (!gRenderLib) {
      NSError *err = nil;
      gRenderLib = [gDev newLibraryWithSource:kSource options:[MTLCompileOptions new] error:&err];
      if (!gRenderLib) { fprintf(stderr, "render compile: %s\n", err.description.UTF8String); exit(1); }
   }
   MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
   d.vertexFunction = [gRenderLib newFunctionWithName:second ? @"vfullz" : @"vhalfz"];
   d.fragmentFunction = [gRenderLib newFunctionWithName:second ? @"f1b" : @"f1"];
   d.rasterSampleCount = z->samples;
   d.colorAttachments[0].pixelFormat = RGBA8;
   if (z_has_depth(z->zfmt)) d.depthAttachmentPixelFormat = z->zfmt;
   if (z_has_stencil(z->zfmt)) d.stencilAttachmentPixelFormat = z->zfmt;
   return d;
}

static id<MTLDepthStencilState> z_state(const ZSpec *z, bool second)
{
   MTLDepthStencilDescriptor *d = [MTLDepthStencilDescriptor new];
   if (z->depth) {
      d.depthCompareFunction = MTLCompareFunctionLess;
      d.depthWriteEnabled = YES;
   }
   if (z->stencil) {
      MTLStencilDescriptor *s = [MTLStencilDescriptor new];
      s.stencilCompareFunction = second ? MTLCompareFunctionNotEqual : MTLCompareFunctionAlways;
      s.depthStencilPassOperation = second ? MTLStencilOperationKeep : MTLStencilOperationReplace;
      s.readMask = s.writeMask = 0xff;
      d.frontFaceStencil = d.backFaceStencil = s;
   }
   return [gDev newDepthStencilStateWithDescriptor:d];
}

static void z_one(const ZSpec *z)
{
   NSError *err = nil;
   bool two = z->mode == Z_TWO_PASS;
   id<MTLRenderPipelineState> pso[2];
   for (unsigned i = 0; i < (two ? 2u : 1u); i++) {
      pso[i] = [gDev newRenderPipelineStateWithDescriptor:z_desc(z, i) error:&err];
      if (!pso[i]) { printf("FAIL: %s pipeline %u: %s\n", z->name, i, err.description.UTF8String); return; }
   }
   bool ms = z->samples > 1;
   MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:RGBA8
      width:RSIZE height:RSIZE mipmapped:NO];
   td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
   td.storageMode = MTLStorageModeShared;
   id<MTLTexture> out = [gDev newTextureWithDescriptor:td];
   id<MTLTexture> color = out;
   if (ms) {
      MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:RGBA8
         width:RSIZE height:RSIZE mipmapped:NO];
      md.textureType = MTLTextureType2DMultisample;
      md.sampleCount = z->samples;
      md.usage = MTLTextureUsageRenderTarget;
      md.storageMode = MTLStorageModePrivate;
      color = [gDev newTextureWithDescriptor:md];
   }
   MTLTextureDescriptor *zd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:z->zfmt
      width:RSIZE height:RSIZE mipmapped:NO];
   if (ms) {
      zd.textureType = MTLTextureType2DMultisample;
      zd.sampleCount = z->samples;
   }
   zd.usage = MTLTextureUsageRenderTarget;
   zd.storageMode = MTLStorageModePrivate;
   id<MTLTexture> zt = [gDev newTextureWithDescriptor:zd];
   id<MTLTexture> zres = nil;
   if (z->mode == Z_RESOLVE) {
      MTLTextureDescriptor *rd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:z->zfmt
         width:RSIZE height:RSIZE mipmapped:NO];
      rd.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
      rd.storageMode = MTLStorageModePrivate;
      zres = [gDev newTextureWithDescriptor:rd];
   }
   for (unsigned i = 0; i < (two ? 2u : 1u); i++) {
      MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
      MTLRenderPassColorAttachmentDescriptor *c = pass.colorAttachments[0];
      c.texture = color;
      c.clearColor = MTLClearColorMake(0, 0, 0, 0);
      c.loadAction = i ? MTLLoadActionLoad : MTLLoadActionClear;
      if (ms) {
         c.resolveTexture = out;
         c.storeAction = two && !i ? MTLStoreActionStoreAndMultisampleResolve
                                   : MTLStoreActionMultisampleResolve;
      } else {
         c.storeAction = MTLStoreActionStore;
      }
      MTLLoadAction zload = i ? MTLLoadActionLoad : MTLLoadActionClear;
      MTLStoreAction zstore = z->mode == Z_DISCARD ? MTLStoreActionDontCare
                            : z->mode == Z_RESOLVE ? MTLStoreActionMultisampleResolve
                            : MTLStoreActionStore;
      if (z_has_depth(z->zfmt)) {
         pass.depthAttachment.texture = zt;
         pass.depthAttachment.clearDepth = 1.0;
         pass.depthAttachment.loadAction = zload;
         pass.depthAttachment.storeAction = zstore;
         if (zres) {
            pass.depthAttachment.resolveTexture = zres;
            pass.depthAttachment.depthResolveFilter = MTLMultisampleDepthResolveFilterSample0;
         }
      }
      if (z_has_stencil(z->zfmt)) {
         pass.stencilAttachment.texture = zt;
         pass.stencilAttachment.clearStencil = 0;
         pass.stencilAttachment.loadAction = zload;
         pass.stencilAttachment.storeAction =
            z->mode == Z_RESOLVE ? MTLStoreActionDontCare : zstore;
      }
      id<MTLCommandBuffer> cb = [gQueue commandBuffer];
      id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
      [enc setRenderPipelineState:pso[i]];
      [enc setDepthStencilState:z_state(z, i)];
      if (z->stencil) [enc setStencilReferenceValue:1];
      [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      [enc endEncoding];
      [cb commit];
      [cb waitUntilCompleted];
      if (cb.error)
         printf("  %s pass %u: command buffer error: %s\n", z->name, i, cb.error.description.UTF8String);
      if (two && !i) {
         char tag[64];
         snprintf(tag, sizeof tag, "%s_load", z->name);
         sleep(1);
         mark(tag);
      }
   }

   // One pass: K0 times coverage over cleared 0, as in render_one. Two
   // passes: K0 inside the first triangle, K1 outside, edge pixels a blend
   // K1 + (K0 - K1) f (f from green: K0 0.5, K1 0).
   const float *k0 = kColors[0], k1[4] = {1.0f, 0.0f, 0.5f, 1.0f};
   unsigned bad = 0, full = 0, empty = 0, partial = 0;
   float *rgba = malloc(RSIZE * RSIZE * 16);
   read_tex(out, RGBA8, rgba);
   float tol = 2.5f / 255;
   for (unsigned i = 0; i < RSIZE * RSIZE; i++) {
      const float *g = rgba + 4 * i;
      float f = two ? g[1] / 0.5f : g[3] / k0[3];
      bool ok = true;
      for (unsigned ch = 0; ch < 4; ch++) {
         float want = two ? k1[ch] + (k0[ch] - k1[ch]) * f : k0[ch] * f;
         ok &= fabsf(g[ch] - want) <= tol;
      }
      if (!ok) { bad++; continue; }
      if (f > 1 - tol) full++;
      else if (f < tol) empty++;
      else partial++;
   }
   free(rgba);
   bool ok = !bad && full && empty && (!ms || partial);
   printf("%s: zrender %s, %u samples, %s: %u inside, %u outside, %u partial, %u wrong pixels\n",
          ok ? "PASS" : "FAIL", z->name, z->samples,
          two ? "store + load" : z->mode == Z_DISCARD ? "depth discarded" : "depth resolved",
          full, empty, partial, bad);
}

static void zrender_all(void)
{
   sleep(3);
   for (unsigned i = 0; i < NZRENDERS; i++) {
      mark(kZRenders[i].name);
      z_one(&kZRenders[i]);
      fflush(stdout);
      sleep(3);
   }
   mark("end");
}

static void z_archive(const char *dir)
{
   for (unsigned i = 0; i < NZRENDERS; i++) {
      for (unsigned p = 0; p < (kZRenders[i].mode == Z_TWO_PASS ? 2u : 1u); p++) {
         NSError *err = nil;
         id<MTLBinaryArchive> ar = [gDev newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:&err];
         if (![ar addRenderPipelineFunctionsWithDescriptor:z_desc(&kZRenders[i], p) error:&err]) {
            printf("ARCHIVE %s pass %u: add failed: %s\n", kZRenders[i].name, p, err.description.UTF8String);
            continue;
         }
         NSString *path = [NSString stringWithFormat:@"%s/%s_p%u.metallib-archive", dir, kZRenders[i].name, p];
         if (![ar serializeToURL:[NSURL fileURLWithPath:path] error:&err])
            printf("ARCHIVE %s pass %u: serialize failed: %s\n", kZRenders[i].name, p, err.description.UTF8String);
         else
            printf("ARCHIVE %s pass %u -> %s\n", kZRenders[i].name, p, path.UTF8String);
      }
   }
}

// ---- tiny render pass throughput (Linux row 19 reference) ----
static double now_us(void)
{
   struct timespec t;
   clock_gettime(CLOCK_MONOTONIC, &t);
   return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}

static void rburst(unsigned n)
{
   NSError *err = nil;
   if (!gRenderLib) {
      gRenderLib = [gDev newLibraryWithSource:kSource options:[MTLCompileOptions new] error:&err];
      if (!gRenderLib) { fprintf(stderr, "render compile: %s\n", err.description.UTF8String); exit(1); }
   }
   MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
   d.vertexFunction = [gRenderLib newFunctionWithName:@"vhalf"];
   d.fragmentFunction = [gRenderLib newFunctionWithName:@"f1"];
   d.colorAttachments[0].pixelFormat = RGBA8;
   id<MTLRenderPipelineState> pso = [gDev newRenderPipelineStateWithDescriptor:d error:&err];
   if (!pso) { printf("FAIL rburst pipeline: %s\n", err.description.UTF8String); return; }
   enum { K = 8 };
   NSMutableArray<id<MTLTexture>> *tex = [NSMutableArray arrayWithCapacity:K];
   for (unsigned k = 0; k < K; k++) {
      MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:RGBA8
         width:64 height:64 mipmapped:NO];
      td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
      td.storageMode = MTLStorageModePrivate;
      [tex addObject:[gDev newTextureWithDescriptor:td]];
   }
   id<MTLCommandQueue> q2 = [gDev newCommandQueue];
   void (^encode)(id<MTLCommandBuffer>, unsigned) = ^(id<MTLCommandBuffer> cb, unsigned i) {
      MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
      pass.colorAttachments[0].texture = tex[i % K];
      pass.colorAttachments[0].loadAction = MTLLoadActionClear;
      pass.colorAttachments[0].storeAction = MTLStoreActionStore;
      pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
      id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
      [enc setRenderPipelineState:pso];
      [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      [enc endEncoding];
   };
   for (int mode = 0; mode < 4; mode++) {
      for (int rep = 0; rep < 2; rep++) { // rep 0 warms up
         double t0 = now_us();
         id<MTLCommandBuffer> last = nil, last2 = nil;
         if (mode == 1) {
            last = [gQueue commandBuffer];
            for (unsigned i = 0; i < n; i++) encode(last, i);
            [last commit];
         } else {
            for (unsigned i = 0; i < n; i++) {
               id<MTLCommandQueue> q = (mode == 2 && (i & 1)) ? q2 : gQueue;
               id<MTLCommandBuffer> cb = [q commandBuffer];
               encode(cb, i);
               [cb commit];
               if (mode == 3) [cb waitUntilCompleted];
               if (q == q2) last2 = cb; else last = cb;
            }
         }
         [last waitUntilCompleted];
         [last2 waitUntilCompleted];
         double us = (now_us() - t0) / n;
         const char *names[] = {"one command buffer per pass", "all passes in one command buffer",
                                "two queues in turn", "wait after each pass"};
         if (rep)
            printf("RBURST %-34s %u passes: %.1f us per pass%s\n", names[mode], n, us,
                   last.error ? " (command buffer error)" : "");
      }
   }
}

// ---- heavy render passes that queue even under the hypervisor (run S) ----
// Each pass carries ~MS ms of GPU work in its fragment shader (or its vertex
// shader), far longer than a traced kick (~35 ms), so macOS has the next
// passes on the rings while one runs: the trace shows whether TA(N+1) runs
// beside 3D(N) on one queue, and what macOS writes for a queued render.
static id<MTLRenderPipelineState> rh_pso(NSString *vs, NSString *fs)
{
   NSError *err = nil;
   MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
   d.vertexFunction = [gRenderLib newFunctionWithName:vs];
   d.fragmentFunction = [gRenderLib newFunctionWithName:fs];
   d.colorAttachments[0].pixelFormat = RGBA8;
   id<MTLRenderPipelineState> pso = [gDev newRenderPipelineStateWithDescriptor:d error:&err];
   if (!pso) { printf("FAIL rheavy pipeline %s/%s: %s\n", vs.UTF8String, fs.UTF8String, err.description.UTF8String); exit(1); }
   return pso;
}

enum { RH_VERTS = 3 * 4096 };

static void rheavy(unsigned n, unsigned target_ms, unsigned vert_ms)
{
   NSError *err = nil;
   if (!gRenderLib) {
      gRenderLib = [gDev newLibraryWithSource:kSource options:[MTLCompileOptions new] error:&err];
      if (!gRenderLib) { fprintf(stderr, "render compile: %s\n", err.description.UTF8String); exit(1); }
   }
   id<MTLRenderPipelineState> pf = rh_pso(@"vfull", @"fheavy");  // heavy 3D
   id<MTLRenderPipelineState> pv = rh_pso(@"vheavy", @"f1");     // heavy TA
   enum { K = 8 };
   NSMutableArray<id<MTLTexture>> *tex = [NSMutableArray arrayWithCapacity:K];
   for (unsigned k = 0; k < K; k++) {
      MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:RGBA8
         width:64 height:64 mipmapped:NO];
      td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
      td.storageMode = MTLStorageModePrivate;
      [tex addObject:[gDev newTextureWithDescriptor:td]];
   }
   __block unsigned itf = 0, itv = 0;
   // heavy: 0 = fragment, 1 = vertex; load: keep the previous contents
   void (^encode)(id<MTLCommandBuffer>, unsigned, int, bool) = ^(id<MTLCommandBuffer> cb, unsigned t, int heavy, bool load) {
      MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
      pass.colorAttachments[0].texture = tex[t % K];
      pass.colorAttachments[0].loadAction = load ? MTLLoadActionLoad : MTLLoadActionClear;
      pass.colorAttachments[0].storeAction = MTLStoreActionStore;
      pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
      id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
      [enc setRenderPipelineState:heavy ? pv : pf];
      unsigned it = heavy ? itv : itf;
      if (heavy) [enc setVertexBytes:&it length:4 atIndex:0];
      else [enc setFragmentBytes:&it length:4 atIndex:0];
      [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:heavy ? RH_VERTS : 3];
      [enc endEncoding];
   };
   // Calibrate each shader to its target of GPU time for one lone pass
   // (vertex passes to vert_ms). A rejected pass (cb.error) is reported and
   // never used for scaling.
   __block NSError *last_err = nil;
   double (^lone)(int) = ^double(int heavy) {
      id<MTLCommandBuffer> cb = [gQueue commandBuffer];
      encode(cb, 0, heavy, false);
      [cb commit];
      [cb waitUntilCompleted];
      last_err = cb.error;
      return (cb.GPUEndTime - cb.GPUStartTime) * 1e3;
   };
   for (int heavy = 0; heavy < 2; heavy++) {
      unsigned *it = heavy ? &itv : &itf;
      const char *what = heavy ? "vertex" : "fragment";
      double tgt = heavy ? (vert_ms < target_ms ? vert_ms : target_ms) : target_ms;
      unsigned ok_it = 0;
      double ok_ms = 0;
      for (*it = 64;; *it *= 4) {
         double ms = lone(heavy);
         if (last_err) {
            printf("RHEAVY calibrate %s: %u steps rejected after %.1f ms GPU: %s\n",
                   what, *it, ms, last_err.localizedDescription.UTF8String);
            break;
         }
         ok_it = *it; ok_ms = ms;
         if (ms >= tgt / 8.0 || *it >= (1u << 30)) break;
      }
      if (!ok_it) { printf("FAIL rheavy calibrate %s: even %u steps rejected\n", what, *it); exit(1); }
      double scaled = ok_it * (tgt / (ok_ms > 0.001 ? ok_ms : 0.001));
      *it = scaled > 2e9 ? 2000000000u : (unsigned)scaled;
      for (;;) {
         double ms = lone(heavy);
         if (!last_err) {
            printf("RHEAVY calibrate %s: %u steps -> %.1f ms GPU per lone pass%s\n", what, *it, ms,
                   heavy ? [NSString stringWithFormat:@" (%u vertices)", RH_VERTS].UTF8String : "");
            break;
         }
         printf("RHEAVY calibrate %s: %u steps rejected after %.1f ms GPU: %s, halving\n",
                what, *it, ms, last_err.localizedDescription.UTF8String);
         if (*it <= ok_it) { printf("FAIL rheavy calibrate %s\n", what); exit(1); }
         *it /= 2;
      }
   }
   struct { const char *name; int heavy; bool onecb, dep; } modes[] = {
      { "rh_frag_cb",   0, false, false }, // heavy 3D, 8 targets, one command buffer per pass
      { "rh_frag_onecb",0, true,  false }, // heavy 3D, 8 targets, all passes in one command buffer
      { "rh_frag_dep",  0, false, true  }, // heavy 3D, one target, each pass loads the previous one
      { "rh_vert_cb",   1, false, false }, // heavy TA, 8 targets, one command buffer per pass
      { "rh_vert_onecb",1, true,  false }, // heavy TA, 8 targets, all passes in one command buffer
   };
   sleep(3);
   for (unsigned m = 0; m < sizeof(modes) / sizeof(modes[0]); m++) {
      mark(modes[m].name);
      NSMutableArray<id<MTLCommandBuffer>> *cbs = [NSMutableArray array];
      double t0 = now_us();
      if (modes[m].onecb) {
         id<MTLCommandBuffer> cb = [gQueue commandBuffer];
         for (unsigned i = 0; i < n; i++) encode(cb, i, modes[m].heavy, false);
         [cb commit];
         [cbs addObject:cb];
      } else {
         for (unsigned i = 0; i < n; i++) {
            id<MTLCommandBuffer> cb = [gQueue commandBuffer];
            encode(cb, modes[m].dep ? 0 : i, modes[m].heavy, modes[m].dep && i > 0);
            [cb commit];
            [cbs addObject:cb];
         }
      }
      [cbs.lastObject waitUntilCompleted];
      double wall = (now_us() - t0) / 1e3;
      double s0 = cbs[0].GPUStartTime, prev_end = 0;
      unsigned over = 0;
      for (unsigned i = 0; i < cbs.count; i++) {
         id<MTLCommandBuffer> cb = cbs[i];
         double s = (cb.GPUStartTime - s0) * 1e3, e = (cb.GPUEndTime - s0) * 1e3;
         if (i && s < prev_end) over++;
         printf("RHEAVY %s cb %u: GPU %.2f .. %.2f ms (%.2f)%s%s%s\n", modes[m].name, i, s, e, e - s,
                i && s < prev_end ? " starts before the previous cb ends" : "",
                cb.error ? " ERROR: " : "", cb.error ? cb.error.localizedDescription.UTF8String : "");
         prev_end = e;
      }
      printf("RHEAVY %s: %u passes, %.1f ms wall, %.1f ms per pass, %u command buffers start before the previous ends\n",
             modes[m].name, n, wall, wall / n, over);
      fflush(stdout);
      sleep(3);
   }
   mark("end");
}

int main(int argc, const char **argv)
{
   @autoreleasepool {
      if (argc < 2) {
         fprintf(stderr, "usage: %s bench | info | archive DIR | sg | trace | render | rarchive DIR | zrender | zarchive DIR | rburst [N] | rheavy [N] [MS] [VMS]\n", argv[0]);
         return 2;
      }
      gDev = MTLCreateSystemDefaultDevice();
      gQueue = [gDev newCommandQueue];
      printf("DEVICE %s\n", gDev.name.UTF8String);
      build_all();
      compile_t();
      if (!strcmp(argv[1], "bench"))
         bench();
      else if (!strcmp(argv[1], "info"))
         print_info();
      else if (!strcmp(argv[1], "archive") && argc > 2)
         archive(argv[2]);
      else if (!strcmp(argv[1], "sg"))
         sg_all();
      else if (!strcmp(argv[1], "trace"))
         trace();
      else if (!strcmp(argv[1], "render"))
         render_all();
      else if (!strcmp(argv[1], "rarchive") && argc > 2)
         render_archive(argv[2]);
      else if (!strcmp(argv[1], "rburst"))
         rburst(argc > 2 ? (unsigned)atoi(argv[2]) : 3000);
      else if (!strcmp(argv[1], "rheavy"))
         rheavy(argc > 2 ? (unsigned)atoi(argv[2]) : 8, argc > 3 ? (unsigned)atoi(argv[3]) : 200,
                argc > 4 ? (unsigned)atoi(argv[4]) : 12);
      else if (!strcmp(argv[1], "zrender"))
         zrender_all();
      else if (!strcmp(argv[1], "zarchive") && argc > 2)
         z_archive(argv[2]);
      else
         return 2;
   }
   return 0;
}
