/* launch [N]: cost per launch in a chain of N dependent small kernels. Uses llama.cpp's real add_row and rms_norm_mul.
 * Each row changes one factor. Wall time of N launches minus that of N/4, so submit and wait cost drop out. */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e6 + t.tv_nsec * 1e-3; }
static cl_context c; static cl_command_queue q; static cl_device_id d; static int N = 256;
static const char *PRE = "#pragma OPENCL EXTENSION cl_khr_subgroups : enable\n#pragma OPENCL EXTENSION cl_khr_fp16 : enable\n";
static const char *OWN =
"kernel void inc(global float *a) { a[get_global_id(0)] += 1.0f; }\n"
"kernel void inc_off(global float4 *a, ulong o, global float4 *b, ulong p) { a = (global float4*)((global char*)a + o); b = (global float4*)((global char*)b + p); a[get_global_id(0)] = b[get_global_id(0)] + 1.0f; }\n"
"kernel void div32(global float4 *a, int ne) { uint g = get_global_id(0); a[g] += (float)(g - (g/ne)*ne); }\n"
"kernel void loc(global float *a, local float *t) { uint l = get_local_id(0); t[l] = a[get_global_id(0)]; a[get_global_id(0)] = t[l] + 1.0f; }\n"
"kernel void bar(global float *a, local float *t) { uint l = get_local_id(0); t[l] = a[get_global_id(0)]; barrier(CLK_LOCAL_MEM_FENCE); a[get_global_id(0)] = t[l^1] + 1.0f; }\n"
"kernel void sgr(global float *a) { a[get_global_id(0)] = sub_group_reduce_add(a[get_global_id(0)]) * 0.01f; }\n"
"kernel void nop(global float *a) { if (get_global_id(0) == 99999999) a[0] = 1; }\n";
static char *slurp(const char *p) { FILE *f = fopen(p, "r"); if (!f) { perror(p); exit(1); } char *b = calloc(1, 1 << 20); strcpy(b, PRE); fread(b + strlen(b), 1, 900000, f); fclose(f); return b; }
static cl_kernel K(const char *src, const char *name) { cl_int e; cl_program p = clCreateProgramWithSource(c, 1, &src, NULL, &e); if (clBuildProgram(p, 1, &d, "-cl-std=CL3.0 -cl-mad-enable -cl-fast-relaxed-math", NULL, NULL)) { static char l[9999]; clGetProgramBuildInfo(p, d, CL_PROGRAM_BUILD_LOG, 9999, l, NULL); printf("%s: %s\n", name, l); exit(1); } cl_kernel k = clCreateKernel(p, name, &e); if (e) { printf("%s %d\n", name, e); exit(1); } return k; }
struct L { cl_kernel k; size_t g, l; };
static double run(struct L *s, int ns, int n) { double best = 1e12; for (int r = 0; r < 12; r++) { double t = now(); for (int i = 0; i < n; i++) clEnqueueNDRangeKernel(q, s[i % ns].k, 1, NULL, &s[i % ns].g, &s[i % ns].l, 0, NULL, NULL); clFinish(q); t = now() - t; if (t < best) best = t; } return best; }
static void row(const char *w, struct L *s, int ns) { run(s, ns, 8); double a = run(s, ns, N / 4), b = run(s, ns, N); printf("%-46s %6.1f us\n", w, (b - a) / (N - N / 4)); }
int main(int ac, char **av) {
   if (ac > 1) N = atoi(av[1]); cl_platform_id p; cl_int e; clGetPlatformIDs(1, &p, NULL); clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL); c = clCreateContext(NULL, 1, &d, NULL, NULL, &e); q = clCreateCommandQueueWithProperties(c, d, NULL, &e);
   const char *D = getenv("KDIR") ?: "../llama.cpp/ggml/src/ggml-opencl/kernels"; char f[500]; snprintf(f, 500, "%s/add.cl", D); char *add = slurp(f); snprintf(f, 500, "%s/rms_norm.cl", D); char *rms = slurp(f);
   static float Z[65536]; for (int i = 0; i < 65536; i++) Z[i] = 1.0f; cl_mem A = clCreateBuffer(c, CL_MEM_COPY_HOST_PTR, sizeof Z, Z, &e), B = clCreateBuffer(c, CL_MEM_COPY_HOST_PTR, sizeof Z, Z, &e);
   cl_ulong z = 0; int one = 1, ne = 384, n0 = 1536; cl_ulong nb = 1536 * 4; float eps = 1e-6f;
   cl_kernel nop = K(OWN, "nop"), inc = K(OWN, "inc"), inc2 = K(OWN, "inc"), off = K(OWN, "inc_off"), dv = K(OWN, "div32"), loc = K(OWN, "loc"), bar = K(OWN, "bar"), sgr = K(OWN, "sgr"), ar = K(add, "kernel_add_row"), rn = K(rms, "kernel_rms_norm_mul");
#define S(k, i, v) clSetKernelArg(k, i, sizeof(v), &v)
   S(nop, 0, A); S(inc, 0, A); S(inc2, 0, A); S(off, 0, A); S(off, 1, z); S(off, 2, A); S(off, 3, z); S(dv, 0, A); S(dv, 1, ne); S(loc, 0, A); clSetKernelArg(loc, 1, 256, NULL); S(bar, 0, A); clSetKernelArg(bar, 1, 256, NULL); S(sgr, 0, A);
   S(ar, 0, A); S(ar, 1, z); S(ar, 2, B); S(ar, 3, z); S(ar, 4, A); S(ar, 5, z); S(ar, 6, ne); { int i = 0; S(rn, i, A); i++; S(rn, i, z); i++; S(rn, i, B); i++; S(rn, i, z); i++; S(rn, i, A); i++; S(rn, i, z); i++; S(rn, i, n0); i++; for (int j = 0; j < 3; j++, i++) S(rn, i, one); for (int j = 0; j < 3; j++, i++) S(rn, i, nb); S(rn, i, n0); i++; for (int j = 0; j < 3; j++, i++) S(rn, i, one); for (int j = 0; j < 3; j++, i++) S(rn, i, nb); for (int j = 0; j < 3; j++, i++) S(rn, i, nb); S(rn, i, eps); i++; clSetKernelArg(rn, i, 128, NULL); }
#define R(w, ...) do { struct L s[] = {__VA_ARGS__}; row(w, s, sizeof s / sizeof *s); } while (0)
   R("nop, 1 group of 64", {nop, 64, 64}); R("inc, 1 group of 64", {inc, 64, 64}); R("inc, 6 groups of 64", {inc, 384, 64}); R("inc, 16 groups of 64", {inc, 1024, 64}); R("inc, 64 groups of 64", {inc, 4096, 64}); R("inc, 1 group of 512", {inc, 512, 512}); R("inc, 12 groups of 32", {inc, 384, 32});
   R("inc + same code, other program", {inc, 384, 64}, {inc2, 384, 64}); R("inc with offsets (4 args)", {off, 384, 64}); R("32-bit division", {dv, 384, 64}); R("local memory", {loc, 384, 64}); R("local memory + barrier", {bar, 384, 64}); R("subgroup reduce", {sgr, 384, 64});
   R("llama add_row (384 items, 64 per group)", {ar, 384, 64}); R("llama rms_norm_mul (1 group of 512)", {rn, 512, 512}); R("llama rms_norm_mul (1 group of 256)", {rn, 256, 256}); R("llama rms_norm_mul (1 group of 64)", {rn, 64, 64});
   R("alternating add_row, rms_norm_mul", {ar, 384, 64}, {rn, 512, 512}); R("alternating add_row, rms, inc, div, bar, sgr", {ar, 384, 64}, {rn, 512, 512}, {inc, 384, 64}, {dv, 384, 64}, {bar, 384, 64}, {sgr, 384, 64});
}
