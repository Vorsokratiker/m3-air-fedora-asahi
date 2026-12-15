/* smat: simdgroup_matrix_fma_mesa from OpenCL C: D = A*B + C on 8x8 blocks against the CPU, plus peak rate and
 * the link error for other unresolved functions. Layout: row = ((l>>1)&3) | (l>>4)<<2, col = e | (l&1)<<1 | ((l>>3)&1)<<2. */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static const char *SRC =
"#pragma OPENCL EXTENSION cl_khr_subgroups : enable\n"
"#ifndef cl_mesa_simdgroup_matrix\n#error no cl_mesa_simdgroup_matrix\n#endif\n"
"float2 simdgroup_matrix_fma_mesa(float2, float2, float2);\n"
"kernel void one(global const float *A, global const float *B, global const float *C, global float *D) {\n"
"  uint l = get_sub_group_local_id(), o = get_group_id(0)*64 + ((((l>>1)&3) | ((l>>4)<<2))*8) + (((l&1)<<1) | (((l>>3)&1)<<2));\n"
"  vstore2(simdgroup_matrix_fma_mesa(vload2(0, A+o), vload2(0, B+o), vload2(0, C+o)), 0, D+o); }\n"
"kernel void rate(global const float *A, global const float *B, global const float *C, global float *D) {\n"
"  uint l = get_sub_group_local_id(), o = (get_group_id(0)&63)*64 + l*2;\n"
"  float2 a = vload2(0, A+o), b = vload2(0, B+o), x = 0, y = 1, z = 2, w = 3;\n"
"  for (int i = 0; i < 512; i++) { x = simdgroup_matrix_fma_mesa(a, b, x); y = simdgroup_matrix_fma_mesa(a, b, y); z = simdgroup_matrix_fma_mesa(a, b, z); w = simdgroup_matrix_fma_mesa(a, b, w); }\n"
"  x += y + z + w; if (x.x == 12345.0f) vstore2(x, 0, D+o); }\n";
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
int main(void) {
   cl_platform_id p; cl_device_id d; cl_int e; clGetPlatformIDs(1, &p, NULL); clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL);
   cl_context c = clCreateContext(NULL, 1, &d, NULL, NULL, &e); cl_command_queue q = clCreateCommandQueueWithProperties(c, d, NULL, &e);
   static float A[4096], B[4096], C[4096], D[4096]; char log[4096] = "";
   for (int i = 0; i < 4096; i++) A[i] = rand() % 17 - 8, B[i] = rand() % 17 - 8, C[i] = rand() % 99;
   cl_program pr = clCreateProgramWithSource(c, 1, &SRC, NULL, &e);
   if (clBuildProgram(pr, 1, &d, "-cl-std=CL3.0", NULL, NULL)) { clGetProgramBuildInfo(pr, d, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL); printf("build failed: %s\n", log); return 1; }
   cl_mem m[4]; float *h[4] = {A, B, C, D}; for (int i = 0; i < 4; i++) m[i] = clCreateBuffer(c, CL_MEM_COPY_HOST_PTR, sizeof A, h[i], &e);
   cl_kernel k = clCreateKernel(pr, "one", &e); for (int i = 0; i < 4; i++) clSetKernelArg(k, i, 8, &m[i]);
   size_t g = 2048, l = 32; e = clEnqueueNDRangeKernel(q, k, 1, NULL, &g, &l, 0, NULL, NULL);
   e |= clEnqueueReadBuffer(q, m[3], CL_TRUE, 0, sizeof D, D, 0, NULL, NULL); int bad = 0;
   for (int b = 0; b < 64; b++) for (int r = 0; r < 8; r++) for (int s = 0; s < 8; s++) { float v = C[b*64+r*8+s]; for (int x = 0; x < 8; x++) v += A[b*64+r*8+x] * B[b*64+x*8+s]; bad += v != D[b*64+r*8+s]; }
   printf("8x8 multiply-add: %d of 4096 wrong (err %d)\n", bad, e);
   k = clCreateKernel(pr, "rate", &e); for (int i = 0; i < 4; i++) clSetKernelArg(k, i, 8, &m[i]);
   size_t G = 32 * 16384; double best = 9; for (int i = 0; i < 6; i++) { double t = now(); clEnqueueNDRangeKernel(q, k, 1, NULL, &G, &l, 0, NULL, NULL); clFinish(q); t = now() - t; if (t < best) best = t; }
   printf("rate: %.0f GFLOPS (%.2f ms)\n", 16384.0 * 512 * 4 * 1024 / best / 1e9, best * 1e3);
   const char *s2 = "float2 simdgroup_matrix_fma_mesa(float2, float2, float2); float nothere(float); kernel void f(global float *a) { *a = nothere(*a) + simdgroup_matrix_fma_mesa(*a, *a, *a).x; }";
   pr = clCreateProgramWithSource(c, 1, &s2, NULL, &e); e = clBuildProgram(pr, 1, &d, "", NULL, NULL); clGetProgramBuildInfo(pr, d, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL);
   printf("unresolved function: build returns %d (want nonzero), log: %s\n", e, log); return bad || !e;
}
