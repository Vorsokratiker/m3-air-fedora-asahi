// gpu-matvec: how macOS runs the matrix-vector kernels of llama.cpp on the M3
// (run U, for the generation speed on Linux). Build and run with run-u.sh.
//
//   ./gpu-matvec archive DIR   compiled GPU code, one MTLBinaryArchive per kernel
//   ./gpu-matvec bench         us per launch for each kernel and matrix size
//   ./gpu-matvec token         all matrix-vector launches of one Qwen 1.5B token
//   ./gpu-matvec speed         read speed and instruction rates
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "mvdata.h"

#pragma clang diagnostic ignored "-Wdeprecated-declarations"

// same layout as ggml_metal_kargs_mul_mv
typedef struct {
   int32_t ne00, ne01, ne02;
   uint64_t nb00, nb01, nb02, nb03;
   int32_t ne10, ne11, ne12;
   uint64_t nb10, nb11, nb12, nb13;
   int32_t ne0, ne1, nr0;
   int16_t r2, r3;
} KArgs;
typedef struct { int32_t cols, rows; } MvArgs;
typedef struct { float m, n; uint32_t u5, u6, u7, sh; int32_t rounds; } OpArgs;

static const struct { const char *name; short nsg, nr0; int smem; } kLlama[] = {
   [MV_Q4_K] = {"kernel_mul_mv_q4_K_f32", 2, 2, 16},
   [MV_Q6_K] = {"kernel_mul_mv_q6_K_f32", 2, 2, 16},
   [MV_Q4_0] = {"kernel_mul_mv_q4_0_f32", 2, 4, 16},
   [MV_Q8_0] = {"kernel_mul_mv_q8_0_f32", 4, 2, 32 * 4 * 2},
};
static NSString *const kOwn[] = {
   @"own_q4_K", @"own_q4_K_noload", @"own_q4_K_loadonly", @"empty",
   @"bw_blk8k", @"bw_blk64k", @"bw_par8k", @"bw_lane64",
   @"op_fma", @"op_logic", @"op_iadd", @"op_shift", @"op_imul", @"op_convert", @"op_weight",
};
enum { NLLAMA = 4, NOWN = sizeof(kOwn) / sizeof(kOwn[0]) };

static id<MTLDevice> gDev;
static id<MTLCommandQueue> gQueue;
static NSMutableDictionary<NSString *, id<MTLFunction>> *gFn;
static NSMutableDictionary<NSString *, id<MTLComputePipelineState>> *gPso;

static id<MTLLibrary> library(NSString *file)
{
   NSError *err = nil;
   NSString *src = [NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:&err];
   if (!src) {
      printf("ERROR cannot read %s\n", file.UTF8String);
      return nil;
   }
   MTLCompileOptions *o = [MTLCompileOptions new];
   o.preprocessorMacros = @{@"GGML_METAL_EMBED_LIBRARY" : @"1", @"GGML_METAL_HAS_BF16" : @"1"};
   id<MTLLibrary> lib = [gDev newLibraryWithSource:src options:o error:&err];
   if (!lib)
      printf("ERROR compiling %s: %s\n", file.UTF8String, err.localizedDescription.UTF8String);
   return lib;
}

static void add_function(NSString *name, id<MTLFunction> fn, NSError *err)
{
   id<MTLComputePipelineState> pso = fn ? [gDev newComputePipelineStateWithFunction:fn error:&err] : nil;
   if (!pso) {
      printf("ERROR %s: %s\n", name.UTF8String, err ? err.localizedDescription.UTF8String : "not found");
      return;
   }
   gFn[name] = fn;
   gPso[name] = pso;
   printf("PIPELINE %-26s max threads %4lu, SIMD width %lu\n", name.UTF8String,
          (unsigned long)pso.maxTotalThreadsPerThreadgroup, (unsigned long)pso.threadExecutionWidth);
}

static void build(void)
{
   gFn = [NSMutableDictionary new];
   gPso = [NSMutableDictionary new];
   id<MTLLibrary> own = library(@"own-mv.metal"), llama = library(@"llama-mv.metal");
   for (int i = 0; own && i < NOWN; i++)
      add_function(kOwn[i], [own newFunctionWithName:kOwn[i]], nil);
   for (int i = 0; llama && i < NLLAMA; i++) {
      // FC_MUL_MV = 600: nsg, (nxpsg), ne12, r2, r3, split
      MTLFunctionConstantValues *cv = [MTLFunctionConstantValues new];
      short one = 1, nsg = kLlama[i].nsg;
      bool split = false;
      [cv setConstantValue:&nsg type:MTLDataTypeShort atIndex:600];
      [cv setConstantValue:&one type:MTLDataTypeShort atIndex:602];
      [cv setConstantValue:&one type:MTLDataTypeShort atIndex:603];
      [cv setConstantValue:&one type:MTLDataTypeShort atIndex:604];
      [cv setConstantValue:&split type:MTLDataTypeBool atIndex:605];
      NSString *name = [NSString stringWithUTF8String:kLlama[i].name];
      NSError *err = nil;
      id<MTLFunction> fn = [llama newFunctionWithName:name constantValues:cv error:&err];
      add_function(name, fn, err);
   }
}

static void archive(NSString *dir)
{
   for (NSString *name in [gFn.allKeys sortedArrayUsingSelector:@selector(compare:)]) {
      NSError *err = nil;
      id<MTLBinaryArchive> ar = [gDev newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:&err];
      MTLComputePipelineDescriptor *pd = [MTLComputePipelineDescriptor new];
      pd.computeFunction = gFn[name];
      NSString *path = [NSString stringWithFormat:@"%@/%@.metallib-archive", dir, name];
      bool ok = [ar addComputePipelineFunctionsWithDescriptor:pd error:&err] &&
                [ar serializeToURL:[NSURL fileURLWithPath:path] error:&err];
      printf("ARCHIVE %s: %s\n", name.UTF8String, ok ? "ok" : err.localizedDescription.UTF8String);
   }
}

static id<MTLBuffer> buf(size_t bytes)
{
   id<MTLBuffer> b = [gDev newBufferWithLength:bytes options:MTLResourceStorageModeShared];
   if (!b) {
      printf("ERROR no memory for %zu bytes\n", bytes);
      exit(1);
   }
   return b;
}

static id<MTLBuffer> vector(int n)
{
   id<MTLBuffer> b = buf(n * 4);
   for (int i = 0; i < n; i++)
      ((float *)b.contents)[i] = ((i * 7919) % 2001 - 1000) * 1e-3f;
   return b;
}

typedef void (^Encode)(id<MTLComputeCommandEncoder> enc, int i);

// GPU time in us per launch; `n` launches in one command buffer, best of 8.
// Serial: each launch waits for the one before. Parallel: they may overlap.
static double timed(int n, bool parallel, Encode encode)
{
   double best = 1e30;
   for (int rep = 0; rep < 8; rep++) {
      @autoreleasepool {
         id<MTLCommandBuffer> cb = [gQueue commandBuffer];
         id<MTLComputeCommandEncoder> enc =
            [cb computeCommandEncoderWithDispatchType:parallel ? MTLDispatchTypeConcurrent : MTLDispatchTypeSerial];
         for (int i = 0; i < n; i++)
            encode(enc, i);
         [enc endEncoding];
         [cb commit];
         [cb waitUntilCompleted];
         if (cb.error) {
            printf("ERROR command buffer: %s\n", cb.error.localizedDescription.UTF8String);
            return NAN;
         }
         best = fmin(best, (cb.GPUEndTime - cb.GPUStartTime) * 1e6 / n);
      }
   }
   return best;
}

static MTLSize size3(size_t x) { return MTLSizeMake(x, 1, 1); }

// One matrix-vector launch, set up like ggml_metal_op_mul_mat_mv
static void encode_llama(id<MTLComputeCommandEncoder> enc, enum mv_type t, id<MTLBuffer> w, size_t woff,
                         id<MTLBuffer> x, id<MTLBuffer> y, size_t yoff, int cols, int rows)
{
   int nsg = kLlama[t].nsg, nr0 = kLlama[t].nr0, per = t == MV_Q8_0 ? nr0 : nr0 * nsg;
   uint64_t row = (uint64_t)cols / mv_block(t) * mv_bytes(t);
   KArgs a = {.ne00 = cols, .ne01 = rows, .ne02 = 1, .nb00 = mv_bytes(t), .nb01 = row, .nb02 = row * rows,
              .nb03 = row * rows, .ne10 = cols, .ne11 = 1, .ne12 = 1, .nb10 = 4, .nb11 = cols * 4ull,
              .nb12 = cols * 4ull, .nb13 = cols * 4ull, .ne0 = rows, .ne1 = 1, .nr0 = nr0, .r2 = 1, .r3 = 1};
   [enc setComputePipelineState:gPso[[NSString stringWithUTF8String:kLlama[t].name]]];
   [enc setBytes:&a length:sizeof(a) atIndex:0];
   [enc setBuffer:w offset:woff atIndex:1];
   [enc setBuffer:x offset:0 atIndex:2];
   [enc setBuffer:y offset:yoff atIndex:3];
   [enc setThreadgroupMemoryLength:kLlama[t].smem atIndex:0];
   [enc dispatchThreadgroups:size3((rows + per - 1) / per) threadsPerThreadgroup:MTLSizeMake(32, nsg, 1)];
}

static bool have(NSString *name) { return gPso[name] != nil; }

static void bench(void)
{
   static const struct { enum mv_type t; int cols, rows; } S[] = {
      {MV_Q4_K, 1536, 256},    {MV_Q4_K, 1536, 1536},  {MV_Q4_K, 1536, 8960}, {MV_Q4_K, 8960, 1536},
      {MV_Q6_K, 1536, 256},    {MV_Q6_K, 8960, 1536},  {MV_Q6_K, 1536, 151936},
      {MV_Q4_0, 896, 128},     {MV_Q4_0, 896, 896},    {MV_Q4_0, 896, 4864},  {MV_Q4_0, 4864, 896},
      {MV_Q8_0, 896, 151936},
   };
   printf("BENCH us per launch; 'same' reads one matrix again and again (it may sit in the cache),\n"
          "'many' goes through different matrices of 128 MB or more in all\n");
   for (size_t s = 0; s < sizeof(S) / sizeof(S[0]); s++) {
      @autoreleasepool {
         enum mv_type t = S[s].t;
         int cols = S[s].cols, rows = S[s].rows;
         if (!have([NSString stringWithUTF8String:kLlama[t].name]))
            continue;
         size_t blocks = (size_t)rows * cols / mv_block(t), bytes = blocks * mv_bytes(t);
         size_t step = (bytes + 16383) & ~(size_t)16383;
         int copies = bytes >= (128u << 20) ? 1 : (int)((128u << 20) / step) + 1;
         int n = bytes > (64u << 20) ? 8 : bytes > (4u << 20) ? 200 : 400;
         id<MTLBuffer> w = buf(step * copies), x = vector(cols), y = buf((size_t)rows * 4);
         for (int c = 0; c < copies; c++)
            mv_fill(t, (uint8_t *)w.contents + step * c, blocks, c + 1);
         double r[4];
         for (int m = 0; m < 4; m++)
            r[m] = timed(n, m & 1, ^(id<MTLComputeCommandEncoder> enc, int i) {
               encode_llama(enc, t, w, m & 2 ? step * (i % copies) : 0, x, y, 0, cols, rows);
            });
         timed(1, false, ^(id<MTLComputeCommandEncoder> enc, int i) {
            encode_llama(enc, t, w, 0, x, y, 0, cols, rows);
         });
         double e = fmax(mv_error(t, w.contents, x.contents, y.contents, cols, 0, rows < 256 ? rows : 256),
                         mv_error(t, w.contents, x.contents, y.contents, cols, rows - 64, rows));
         printf("BENCH %-24s %5d x %6d: same serial %8.1f parallel %8.1f | many serial %8.1f parallel %8.1f us"
                " (%5.1f GB/s) err %.1e %s\n",
                kLlama[t].name, cols, rows, r[0], r[1], r[2], r[3], bytes / r[2] / 1e3, e, e < 1e-3 ? "ok" : "WRONG");
         fflush(stdout);
         if (t != MV_Q4_K || !have(@"own_q4_K"))
            continue;

         // our kernel: the same blocks, split into four arrays per matrix like on Linux
         size_t off[4], total = 0, part[4] = {blocks * 128, blocks * 12, blocks * 2, blocks * 2};
         for (int p = 0; p < 4; p++) {
            off[p] = total;
            total += (part[p] + 16383) & ~(size_t)16383;
         }
         id<MTLBuffer> f = buf(total * copies);
         for (int c = 0; c < copies; c++) {
            const blk_q4_k *b = (const blk_q4_k *)((uint8_t *)w.contents + step * c);
            uint8_t *o = (uint8_t *)f.contents + total * c;
            for (size_t i = 0; i < blocks; i++) {
               memcpy(o + off[0] + i * 128, b[i].qs, 128);
               memcpy(o + off[1] + i * 12, b[i].scales, 12);
               memcpy(o + off[2] + i * 2, &b[i].d, 2);
               memcpy(o + off[3] + i * 2, &b[i].dmin, 2);
            }
         }
         size_t o0 = off[0], o1 = off[1], o2 = off[2], o3 = off[3];
         for (int k = 2; k >= 0; k--) { // the complete kernel last, its result is checked
            id<MTLComputePipelineState> pso = gPso[kOwn[k]];
            if (!pso)
               continue;
            Encode (^own)(size_t) = ^Encode(size_t mod) {
               return ^(id<MTLComputeCommandEncoder> enc, int i) {
                  size_t base = total * (i % mod);
                  MvArgs a = {cols, rows};
                  [enc setComputePipelineState:pso];
                  [enc setBuffer:f offset:base + o0 atIndex:0];
                  [enc setBuffer:f offset:base + o1 atIndex:1];
                  [enc setBuffer:f offset:base + o2 atIndex:2];
                  [enc setBuffer:f offset:base + o3 atIndex:3];
                  [enc setBuffer:x offset:0 atIndex:4];
                  [enc setBuffer:y offset:0 atIndex:5];
                  [enc setBytes:&a length:sizeof(a) atIndex:6];
                  [enc dispatchThreadgroups:size3((rows + 7) / 8) threadsPerThreadgroup:size3(32)];
               };
            };
            for (int m = 0; m < 4; m++)
               r[m] = timed(n, m & 1, own(m & 2 ? copies : 1));
            if (k == 0) {
               timed(1, false, own(1));
               e = mv_error(t, w.contents, x.contents, y.contents, cols, 0, rows);
            }
            printf("BENCH %-24s %5d x %6d: same serial %8.1f parallel %8.1f | many serial %8.1f parallel %8.1f us%s\n",
                   kOwn[k].UTF8String, cols, rows, r[0], r[1], r[2], r[3],
                   k ? "" : [NSString stringWithFormat:@" (%5.1f GB/s) err %.1e %s", bytes / r[2] / 1e3, e,
                                                       e < 1e-3 ? "ok" : "WRONG"].UTF8String);
            fflush(stdout);
         }
      }
   }
}

// The matrix-vector launches of one Qwen2.5 1.5B Q4_K_M token, about 980 MB of
// different weights. Launches that llama.cpp lets overlap do so here as well.
static void token(void)
{
   if (!have(@"kernel_mul_mv_q4_K_f32") || !have(@"kernel_mul_mv_q6_K_f32"))
      return;
   typedef struct { enum mv_type t; int cols, rows; bool wait; size_t off; } Step;
   static Step st[28 * 7 + 1];
   int n = 0;
   size_t total = 0;
   for (int l = 0; l <= 28; l++) {
      bool six = l % 2;
      Step layer[7] = {{MV_Q4_K, 1536, 1536, true, 0}, {MV_Q4_K, 1536, 256, false, 0},
                       {six ? MV_Q6_K : MV_Q4_K, 1536, 256, false, 0}, {MV_Q4_K, 1536, 1536, true, 0},
                       {MV_Q4_K, 1536, 8960, true, 0}, {MV_Q4_K, 1536, 8960, false, 0},
                       {six ? MV_Q6_K : MV_Q4_K, 8960, 1536, true, 0}};
      Step last = {MV_Q6_K, 1536, 151936, true, 0};
      for (int i = 0; i < (l < 28 ? 7 : 1); i++) {
         Step s = l < 28 ? layer[i] : last;
         size_t b = (size_t)s.rows * s.cols / mv_block(s.t) * mv_bytes(s.t);
         s.off = total;
         total += (b + 16383) & ~(size_t)16383;
         st[n++] = s;
      }
   }
   id<MTLBuffer> w = buf(total), x = vector(8960), y = buf(4 << 20);
   for (int i = 0; i < n; i++)
      mv_fill(st[i].t, (uint8_t *)w.contents + st[i].off, (size_t)st[i].rows * st[i].cols / mv_block(st[i].t), i + 1);
   for (int part = 0; part < 4; part++) {
      static const char *const what[] = {"all matrix-vector launches", "only q4_K", "only q6_K", "all, none overlapping"};
      int launches = 0;
      for (int i = 0; i < n; i++)
         launches += part == 0 || part == 3 || (part == 1) == (st[i].t == MV_Q4_K);
      double us = timed(1, true, ^(id<MTLComputeCommandEncoder> enc, int i0) {
         for (int i = 0; i < n; i++) {
            if ((part == 1 && st[i].t != MV_Q4_K) || (part == 2 && st[i].t != MV_Q6_K))
               continue;
            if (st[i].wait || part == 3)
               [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];
            encode_llama(enc, st[i].t, w, st[i].off, x, y, i % 3 << 20, st[i].cols, st[i].rows);
         }
      });
      printf("TOKEN %-28s %3d launches %7.2f ms\n", what[part], launches, us / 1e3);
      fflush(stdout);
   }
   printf("TOKEN weights %.0f MB\n", total / 1e6);
}

static void speed(void)
{
   id<MTLBuffer> o = buf(4096);
   static const struct { int k; size_t block; } B[] = {{4, 8192}, {5, 65536}, {6, 8192}, {7, 16384}};
   static const size_t total[] = {4u << 20, 8u << 20, 256u << 20};
   id<MTLBuffer> a = buf(256u << 20);
   memset(a.contents, 7, a.length);
   for (int i = 0; i < 4; i++)
      for (int s = 0; s < 3; s++)
         for (int l = 32; l <= 256; l *= 8) {
            id<MTLComputePipelineState> pso = gPso[kOwn[B[i].k]];
            if (!pso)
               continue;
            size_t groups = total[s] / B[i].block * 32 / l;
            double us = timed(s == 2 ? 4 : 100, false, ^(id<MTLComputeCommandEncoder> enc, int j) {
               [enc setComputePipelineState:pso];
               [enc setBuffer:a offset:0 atIndex:0];
               [enc setBuffer:o offset:0 atIndex:1];
               [enc dispatchThreadgroups:size3(groups) threadsPerThreadgroup:size3(l)];
            });
            printf("READ %-10s %3zu MB, group %3d: %6.1f GB/s\n", kOwn[B[i].k].UTF8String, total[s] >> 20, l,
                   total[s] / us / 1e3);
         }
   for (int k = 8; k < NOWN; k++) {
      id<MTLComputePipelineState> pso = gPso[kOwn[k]];
      if (!pso)
         continue;
      OpArgs a1 = {.999f, .5f, 0x1234567, 0x7654321, 0xfedcba9, 3, 128};
      const int groups = 4096;
      double us = timed(4, false, ^(id<MTLComputeCommandEncoder> enc, int j) {
         [enc setComputePipelineState:pso];
         [enc setBuffer:o offset:0 atIndex:0];
         [enc setBytes:&a1 length:sizeof(a1) atIndex:1];
         [enc dispatchThreadgroups:size3(groups) threadsPerThreadgroup:size3(128)];
      });
      double steps = groups * 4.0 * a1.rounds * 64 / us; // million per second, 32 threads each
      printf("RATE %-10s %8.1f us, %5.2f steps per clock and core (10 cores at 1338 MHz)\n", kOwn[k].UTF8String, us,
             steps / 10 / 1338);
   }
   id<MTLComputePipelineState> pso = gPso[@"empty"];
   for (int p = 0; pso && p < 2; p++)
      for (int groups = 1; groups <= 1120; groups *= 1120)
         printf("EMPTY %4d groups, %s: %.2f us per launch\n", groups, p ? "parallel" : "serial",
                timed(400, p, ^(id<MTLComputeCommandEncoder> enc, int j) {
                   [enc setComputePipelineState:pso];
                   [enc setBuffer:o offset:0 atIndex:0];
                   [enc dispatchThreadgroups:size3(groups) threadsPerThreadgroup:size3(32)];
                }));
}

int main(int argc, const char **argv)
{
   @autoreleasepool {
      NSString *what = argc > 1 ? [NSString stringWithUTF8String:argv[1]] : @"";
      if (![@[ @"archive", @"bench", @"token", @"speed" ] containsObject:what] ||
          ([what isEqual:@"archive"] && argc < 3)) {
         fprintf(stderr, "usage: %s archive DIR | bench | token | speed\n", argv[0]);
         return 2;
      }
      gDev = MTLCreateSystemDefaultDevice();
      if (!gDev) {
         printf("ERROR no Metal device\n");
         return 1;
      }
      gQueue = [gDev newCommandQueue];
      printf("DEVICE %s\n", gDev.name.UTF8String);
      build();
      if ([what isEqual:@"archive"])
         archive([NSString stringWithUTF8String:argv[2]]);
      else if ([what isEqual:@"bench"])
         bench();
      else if ([what isEqual:@"token"])
         token();
      else
         speed();
   }
   return 0;
}
