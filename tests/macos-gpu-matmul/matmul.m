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
//   ./gpu-matmul trace          each kernel once, small, 3 s apart, MARK lines
//                               (for the hypervisor trace of the launch words)
//   ./gpu-matmul render         one render pass per target configuration
//                               (RGBA8, RGBA16F, 2 / 4 targets, 2x / 4x MSAA),
//                               3 s apart, MARK lines, pixels checked
//   ./gpu-matmul rarchive DIR   one MTLBinaryArchive per render pipeline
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
"fragment F4 f4(VOut in [[stage_in]]) { F4 o; o.c0 = K0; o.c1 = K1; o.c2 = K2; o.c3 = K3; return o; }\n";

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

int main(int argc, const char **argv)
{
   @autoreleasepool {
      if (argc < 2) {
         fprintf(stderr, "usage: %s bench | info | archive DIR | trace | render | rarchive DIR\n", argv[0]);
         return 2;
      }
      gDev = MTLCreateSystemDefaultDevice();
      gQueue = [gDev newCommandQueue];
      printf("DEVICE %s\n", gDev.name.UTF8String);
      build_all();
      if (!strcmp(argv[1], "bench"))
         bench();
      else if (!strcmp(argv[1], "info"))
         print_info();
      else if (!strcmp(argv[1], "archive") && argc > 2)
         archive(argv[2]);
      else if (!strcmp(argv[1], "trace"))
         trace();
      else if (!strcmp(argv[1], "render"))
         render_all();
      else if (!strcmp(argv[1], "rarchive") && argc > 2)
         render_archive(argv[2]);
      else
         return 2;
   }
   return 0;
}
