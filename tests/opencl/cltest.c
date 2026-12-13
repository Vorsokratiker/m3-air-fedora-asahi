/* G15 OpenCL smoke tests: cltest [name...]; prints PASS/FAIL per test. */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *src =
"kernel void vadd(global const float *a, global const float *b, global float *c) {\n"
"  size_t i = get_global_id(0); c[i] = a[i] + b[i]; }\n"
"kernel void saxpy(float s, global const float *x, global float *y) {\n"
"  size_t i = get_global_id(0); y[i] = s * x[i] + y[i]; }\n"
"kernel void reduce(global const float *x, global float *out, local float *t) {\n"
"  size_t l = get_local_id(0), n = get_local_size(0);\n"
"  t[l] = x[get_global_id(0)]; barrier(CLK_LOCAL_MEM_FENCE);\n"
"  for (uint s = (uint)n / 2; s > 0; s >>= 1) { if (l < s) t[l] += t[l + s]; barrier(CLK_LOCAL_MEM_FENCE); }\n"
"  if (l == 0) out[get_group_id(0)] = t[0]; }\n"
"kernel void atom(global int *c) { atomic_add(c, 1); atomic_max(c + 1, (int)get_global_id(0)); }\n"
"#define TS 16\n"
"kernel void mm(int n, global const float *a, global const float *b, global float *c) {\n"
"  local float ta[TS][TS], tb[TS][TS];\n"
"  int r = get_global_id(1), col = get_global_id(0), lr = get_local_id(1), lc = get_local_id(0);\n"
"  float acc = 0;\n"
"  for (int k0 = 0; k0 < n; k0 += TS) {\n"
"    ta[lr][lc] = a[r * n + k0 + lc]; tb[lr][lc] = b[(k0 + lr) * n + col];\n"
"    barrier(CLK_LOCAL_MEM_FENCE);\n"
"    for (int k = 0; k < TS; k++) acc += ta[lr][k] * tb[k][lc];\n"
"    barrier(CLK_LOCAL_MEM_FENCE); }\n"
"  c[r * n + col] = acc; }\n"
"kernel void i64(global long *x) { size_t i = get_global_id(0); x[i] = x[i] * 3 + ((long)i << 33); }\n"
"kernel void ids(global uint *o) { size_t i = get_global_id(0); o[4*i] = i; o[4*i+1] = get_local_id(0); o[4*i+2] = get_group_id(0); o[4*i+3] = get_local_size(0); }\n"
"kernel void dbl_ptr(global float *x, int off) { global float *p = x + off; p[get_global_id(0)] = (float)get_global_id(0) * 0.5f; }\n";

#define CK(e) do { cl_int _e = (e); if (_e) { printf("FAIL %s: %s = %d\n", name, #e, _e); return 1; } } while (0)
static cl_context ctx; static cl_command_queue q; static cl_program prog;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static cl_mem buf(size_t sz, void *init) { cl_int e; return clCreateBuffer(ctx, CL_MEM_READ_WRITE | (init ? CL_MEM_COPY_HOST_PTR : 0), sz, init, &e); }

static int t_vadd(const char *name) {
   size_t n = 1 << 20; float *a = malloc(n * 4), *b = malloc(n * 4), *c = malloc(n * 4);
   for (size_t i = 0; i < n; i++) { a[i] = i * 0.5f; b[i] = 3.0f - i; }
   cl_int e; cl_kernel k = clCreateKernel(prog, "vadd", &e); CK(e);
   cl_mem A = buf(n * 4, a), B = buf(n * 4, b), C = buf(n * 4, NULL);
   CK(clSetKernelArg(k, 0, sizeof A, &A)); CK(clSetKernelArg(k, 1, sizeof B, &B)); CK(clSetKernelArg(k, 2, sizeof C, &C));
   CK(clEnqueueNDRangeKernel(q, k, 1, NULL, &n, NULL, 0, NULL, NULL));
   CK(clEnqueueReadBuffer(q, C, CL_TRUE, 0, n * 4, c, 0, NULL, NULL));
   size_t bad = 0; for (size_t i = 0; i < n; i++) bad += c[i] != a[i] + b[i];
   printf("%s %s: %zu wrong of %zu\n", bad ? "FAIL" : "PASS", name, bad, n); return !!bad;
}
static int t_saxpy(const char *name) {
   size_t n = 1 << 16, l = 64; float *x = malloc(n * 4), *y = malloc(n * 4), *r = malloc(n * 4); float s = 2.5f;
   for (size_t i = 0; i < n; i++) { x[i] = i % 97; y[i] = i % 13; }
   cl_int e; cl_kernel k = clCreateKernel(prog, "saxpy", &e); CK(e);
   cl_mem X = buf(n * 4, x), Y = buf(n * 4, y);
   CK(clSetKernelArg(k, 0, 4, &s)); CK(clSetKernelArg(k, 1, sizeof X, &X)); CK(clSetKernelArg(k, 2, sizeof Y, &Y));
   CK(clEnqueueNDRangeKernel(q, k, 1, NULL, &n, &l, 0, NULL, NULL));
   CK(clEnqueueReadBuffer(q, Y, CL_TRUE, 0, n * 4, r, 0, NULL, NULL));
   size_t bad = 0; for (size_t i = 0; i < n; i++) bad += r[i] != s * x[i] + y[i];
   printf("%s %s: %zu wrong of %zu\n", bad ? "FAIL" : "PASS", name, bad, n); return !!bad;
}
static int t_reduce(const char *name) {
   size_t l = 256, g = 256, n = l * g; float *x = malloc(n * 4), o[256];
   for (size_t i = 0; i < n; i++) x[i] = (i % 7) + 1;
   cl_int e; cl_kernel k = clCreateKernel(prog, "reduce", &e); CK(e);
   cl_mem X = buf(n * 4, x), O = buf(g * 4, NULL);
   CK(clSetKernelArg(k, 0, sizeof X, &X)); CK(clSetKernelArg(k, 1, sizeof O, &O)); CK(clSetKernelArg(k, 2, l * 4, NULL));
   CK(clEnqueueNDRangeKernel(q, k, 1, NULL, &n, &l, 0, NULL, NULL));
   CK(clEnqueueReadBuffer(q, O, CL_TRUE, 0, g * 4, o, 0, NULL, NULL));
   size_t bad = 0; for (size_t j = 0; j < g; j++) { float s = 0; for (size_t i = 0; i < l; i++) s += x[j * l + i]; bad += o[j] != s; }
   printf("%s %s: %zu wrong of %zu groups\n", bad ? "FAIL" : "PASS", name, bad, g); return !!bad;
}
static int t_atom(const char *name) {
   size_t n = 4096; int c[2] = {0, -1};
   cl_int e; cl_kernel k = clCreateKernel(prog, "atom", &e); CK(e);
   cl_mem C = buf(8, c); CK(clSetKernelArg(k, 0, sizeof C, &C));
   CK(clEnqueueNDRangeKernel(q, k, 1, NULL, &n, NULL, 0, NULL, NULL));
   CK(clEnqueueReadBuffer(q, C, CL_TRUE, 0, 8, c, 0, NULL, NULL));
   int bad = c[0] != (int)n || c[1] != (int)n - 1;
   printf("%s %s: count %d max %d (want %zu %zu)\n", bad ? "FAIL" : "PASS", name, c[0], c[1], n, n - 1); return bad;
}
static int t_mm(const char *name) {
   int n = getenv("MM_N") ? atoi(getenv("MM_N")) : 512; size_t g[2] = {n, n}, l[2] = {16, 16};
   float *a = malloc(n * n * 4), *b = malloc(n * n * 4), *c = malloc(n * n * 4);
   for (int i = 0; i < n * n; i++) { a[i] = (i % 5) - 2; b[i] = (i % 3) - 1; }
   cl_int e; cl_kernel k = clCreateKernel(prog, "mm", &e); CK(e);
   cl_mem A = buf(n * n * 4, a), B = buf(n * n * 4, b), C = buf(n * n * 4, NULL);
   CK(clSetKernelArg(k, 0, 4, &n)); CK(clSetKernelArg(k, 1, sizeof A, &A)); CK(clSetKernelArg(k, 2, sizeof B, &B)); CK(clSetKernelArg(k, 3, sizeof C, &C));
   CK(clEnqueueNDRangeKernel(q, k, 2, NULL, g, l, 0, NULL, NULL)); CK(clFinish(q));
   double t = now(); int it = 5;
   for (int i = 0; i < it; i++) CK(clEnqueueNDRangeKernel(q, k, 2, NULL, g, l, 0, NULL, NULL));
   CK(clFinish(q)); t = (now() - t) / it;
   CK(clEnqueueReadBuffer(q, C, CL_TRUE, 0, n * n * 4, c, 0, NULL, NULL));
   int bad = 0; for (int s = 0; s < 512; s++) { int r = (s * 7919) % n, col = (s * 104729) % n; float v = 0;
      for (int kk = 0; kk < n; kk++) v += a[r * n + kk] * b[kk * n + col]; bad += c[r * n + col] != v; }
   printf("%s %s: n=%d %.2f ms %.1f GFLOPS, %d wrong of 512 sampled\n", bad ? "FAIL" : "PASS", name, n, t * 1e3, 2.0 * n * n * n / t * 1e-9, bad); return !!bad;
}
static int t_i64(const char *name) {
   size_t n = 1024; long *x = malloc(n * 8), *r = malloc(n * 8);
   for (size_t i = 0; i < n; i++) x[i] = (long)i * 1000003 - 5;
   cl_int e; cl_kernel k = clCreateKernel(prog, "i64", &e); CK(e);
   cl_mem X = buf(n * 8, x); CK(clSetKernelArg(k, 0, sizeof X, &X));
   CK(clEnqueueNDRangeKernel(q, k, 1, NULL, &n, NULL, 0, NULL, NULL));
   CK(clEnqueueReadBuffer(q, X, CL_TRUE, 0, n * 8, r, 0, NULL, NULL));
   size_t bad = 0; for (size_t i = 0; i < n; i++) bad += r[i] != x[i] * 3 + ((long)i << 33);
   printf("%s %s: %zu wrong of %zu\n", bad ? "FAIL" : "PASS", name, bad, n); return !!bad;
}
static int t_ptr(const char *name) {
   size_t n = 1000; int off = 24; float *r = calloc(n + off, 4);
   cl_int e; cl_kernel k = clCreateKernel(prog, "dbl_ptr", &e); CK(e);
   cl_mem X = buf((n + off) * 4, r); CK(clSetKernelArg(k, 0, sizeof X, &X)); CK(clSetKernelArg(k, 1, 4, &off));
   CK(clEnqueueNDRangeKernel(q, k, 1, NULL, &n, NULL, 0, NULL, NULL));
   CK(clEnqueueReadBuffer(q, X, CL_TRUE, 0, (n + off) * 4, r, 0, NULL, NULL));
   size_t bad = 0; for (size_t i = 0; i < n + off; i++) bad += r[i] != (i < (size_t)off ? 0 : (i - off) * 0.5f);
   printf("%s %s: %zu wrong of %zu\n", bad ? "FAIL" : "PASS", name, bad, n + off); return !!bad;
}
static int t_ids(const char *name) {
   size_t n = getenv("IDS_N") ? atoi(getenv("IDS_N")) : 256, l = getenv("IDS_L") ? atoi(getenv("IDS_L")) : 64; unsigned *o = calloc(n * 4, 4);
   for (size_t i = 0; i < n * 4; i++) o[i] = 0xdeadbeef;
   cl_int e; cl_kernel k = clCreateKernel(prog, "ids", &e); CK(e);
   cl_mem O = buf(n * 16, o); CK(clSetKernelArg(k, 0, sizeof O, &O));
   CK(clEnqueueNDRangeKernel(q, k, 1, NULL, &n, l ? &l : NULL, 0, NULL, NULL));
   CK(clEnqueueReadBuffer(q, O, CL_TRUE, 0, n * 16, o, 0, NULL, NULL));
   size_t bad = 0; for (size_t i = 0; i < n; i++) { if (l && (o[4*i] != i || o[4*i+1] != i % l || o[4*i+2] != i / l || o[4*i+3] != l)) { if (bad < 8) printf("  [%zu] gid %x lid %x grp %x lsz %x\n", i, o[4*i], o[4*i+1], o[4*i+2], o[4*i+3]); bad++; } }
   printf("%s %s: %zu wrong of %zu\n", bad ? "FAIL" : "PASS", name, bad, n); return !!bad;
}
static struct { const char *n; int (*f)(const char *); } T[] = {
   {"vadd", t_vadd}, {"saxpy", t_saxpy}, {"reduce", t_reduce}, {"atom", t_atom}, {"mm", t_mm}, {"i64", t_i64}, {"ptr", t_ptr}, {"ids", t_ids}};

int main(int argc, char **argv) {
   const char *name = "init"; cl_platform_id p; cl_device_id d; cl_int e;
   CK(clGetPlatformIDs(1, &p, NULL)); CK(clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL));
   ctx = clCreateContext(NULL, 1, &d, NULL, NULL, &e); CK(e);
   q = clCreateCommandQueueWithProperties(ctx, d, NULL, &e); CK(e);
   prog = clCreateProgramWithSource(ctx, 1, &src, NULL, &e); CK(e);
   if ((e = clBuildProgram(prog, 1, &d, "", NULL, NULL))) {
      char log[16384]; clGetProgramBuildInfo(prog, d, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
      printf("FAIL build %d:\n%s\n", e, log); return 1; }
   int fails = 0;
   for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) {
      int want = argc < 2; for (int a = 1; a < argc; a++) want |= !strcmp(argv[a], T[i].n);
      if (want) { fflush(stdout); fails += T[i].f(T[i].n); }
   }
   printf("%s: %d failed\n", fails ? "FAIL" : "PASS", fails); return !!fails;
}
