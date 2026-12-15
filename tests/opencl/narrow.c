/* narrow: 8/16/32-bit rotate and mul_hi against the CPU. */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
int main(void) { cl_platform_id p; cl_device_id d; cl_int e; clGetPlatformIDs(1, &p, NULL); clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL); cl_context c = clCreateContext(NULL, 1, &d, NULL, NULL, &e); cl_command_queue q = clCreateCommandQueueWithProperties(c, d, NULL, &e);
 static const char *T[] = {"char", "uchar", "short", "ushort", "int", "uint"}; int tot = 0;
 for (int t = 0; t < 6; t++) { int w = 8 << t / 2; char s[400]; sprintf(s, "kernel void f(global %s *a, global %s *b, global int *o, global int *m) { size_t i = get_global_id(0); o[i] = rotate(a[i], b[i]); m[i] = mul_hi(a[i], b[i]); }", T[t], T[t]); const char *sp = s;
  cl_program pr = clCreateProgramWithSource(c, 1, &sp, NULL, &e); clBuildProgram(pr, 1, &d, "", NULL, NULL); cl_kernel k = clCreateKernel(pr, "f", &e); static uint32_t A[1024], B[1024]; static int O[1024], M[1024]; int n = 1024; for (int i = 0; i < n; i++) A[i] = rand() * 5u, B[i] = rand() * 7u;
  cl_mem a = clCreateBuffer(c, CL_MEM_COPY_HOST_PTR, 4096, A, &e), b = clCreateBuffer(c, CL_MEM_COPY_HOST_PTR, 4096, B, &e), o = clCreateBuffer(c, 0, 4096, 0, &e), m = clCreateBuffer(c, 0, 4096, 0, &e); clSetKernelArg(k, 0, 8, &a); clSetKernelArg(k, 1, 8, &b); clSetKernelArg(k, 2, 8, &o); clSetKernelArg(k, 3, 8, &m);
  size_t g = n; clEnqueueNDRangeKernel(q, k, 1, 0, &g, 0, 0, 0, 0); clEnqueueReadBuffer(q, o, 1, 0, 4096, O, 0, 0, 0); clEnqueueReadBuffer(q, m, 1, 0, 4096, M, 0, 0, 0); int br = 0, bm = 0;
  for (int i = 0; i < n; i++) { int64_t x, y; uint32_t u, v; if (w == 8) u = ((uint8_t *)A)[i], v = ((uint8_t *)B)[i], x = t & 1 ? (int64_t)u : (int8_t)u, y = t & 1 ? (int64_t)v : (int8_t)v; else if (w == 16) u = ((uint16_t *)A)[i], v = ((uint16_t *)B)[i], x = t & 1 ? (int64_t)u : (int16_t)u, y = t & 1 ? (int64_t)v : (int16_t)v; else u = A[i], v = B[i], x = t & 1 ? (int64_t)u : (int32_t)u, y = t & 1 ? (int64_t)v : (int32_t)v;
   uint64_t mask = (1ull << w) - 1; int r = v % w; uint64_t ro = (((uint64_t)u << r) | (u >> (w - r))) & mask; int64_t mh = t & 1 ? (int64_t)(((uint64_t)x * (uint64_t)y) >> w) : (x * y) >> w; int want = t & 1 ? (int)ro : w == 8 ? (int8_t)ro : w == 16 ? (int16_t)ro : (int32_t)ro; br += O[i] != want; bm += M[i] != (int)mh; }
  printf("%-6s rotate %d wrong, mul_hi %d wrong\n", T[t], br, bm); tot += br + bm; } return tot != 0; }
