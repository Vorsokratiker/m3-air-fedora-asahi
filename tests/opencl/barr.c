/* barr [rounds] [seed] [ooo|nobar]: do writes of one launch reach the next launches of the same job?
 * Random chains of dependent kernels over shared buffers; every round is computed on the CPU too and compared exactly.
 * ooo: out-of-order queue, 10 buffers, a barrier only where a launch conflicts with one since the last barrier.
 * nobar: the same without any barrier, has to fail.
 * Uses far away reads (other cores' writes), narrow stores, atomics, local memory, tiny and huge launches. */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned u; typedef unsigned char uc;
static const char *src =
"kernel void far_(global uint *d, global const uint *s, uint n, uint m, uint a) { uint i = get_global_id(0); d[i] = s[(i * m + a) & (n - 1)] * 3u + i; }\n"
"kernel void inpl(global uint *d, global const uint *s, uint n, uint m, uint a) { uint i = get_global_id(0); d[i] = (d[i] ^ a) * 5u + 1u; }\n"
"kernel void byte_(global uint *d, global const uint *s, uint n, uint m, uint a) { uint i = get_global_id(0); global uchar *b = (global uchar *)d; b[i * 4 + (a & 3)] = (uchar)(s[(i + a) & (n - 1)] >> 8); }\n"
"kernel void loc(global uint *d, global const uint *s, uint n, uint m, uint a) { local uint t[64]; uint i = get_global_id(0), l = get_local_id(0); t[l] = s[i]; barrier(CLK_LOCAL_MEM_FENCE); d[i] = t[63 - l] + a; }\n"
"kernel void atom(global uint *d, global const uint *s, uint n, uint m, uint a) { uint i = get_global_id(0); atomic_add((volatile global uint *)&d[(i * m) & 63], s[i] & 0xffff); }\n"
"kernel void one(global uint *d, global const uint *s, uint n, uint m, uint a) { uint i = get_global_id(0); d[(a + i) & (n - 1)] = s[(a * 7 + i * 97) & (n - 1)] + m; }\n";
static const char *nm[] = {"far_", "inpl", "byte_", "loc", "atom", "one"};
static void cpu(int k, u *d, u *s, u n, u m, u a, u g) {
   for (u i = 0; i < g; i++) switch (k) {
      case 0: d[i] = s[(i * m + a) & (n - 1)] * 3u + i; break; case 1: d[i] = (d[i] ^ a) * 5u + 1u; break;
      case 2: ((uc *)d)[i * 4 + (a & 3)] = s[(i + a) & (n - 1)] >> 8; break; case 3: d[i] = s[(i & ~63u) + 63 - (i & 63)] + a; break;
      case 4: d[(i * m) & 63] += s[i] & 0xffff; break; case 5: d[(a + i) & (n - 1)] = s[(a * 7 + i * 97) & (n - 1)] + m; } }
int main(int ac, char **av) {
   int R = ac > 1 ? atoi(av[1]) : 100; cl_platform_id p; cl_device_id d; cl_int e; clGetPlatformIDs(1, &p, NULL); clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL);
   cl_context c = clCreateContext(NULL, 1, &d, NULL, NULL, &e); int ooo = ac > 3, nobar = ooo && !strcmp(av[3], "nobar"), NB = ooo ? 10 : 3; cl_queue_properties qp[] = {CL_QUEUE_PROPERTIES, CL_QUEUE_OUT_OF_ORDER_EXEC_MODE_ENABLE, 0}; cl_command_queue q = clCreateCommandQueueWithProperties(c, d, ooo ? qp : NULL, &e);
   cl_program pr = clCreateProgramWithSource(c, 1, &src, NULL, &e); if (clBuildProgram(pr, 1, &d, "", NULL, NULL)) { puts("build"); return 1; } cl_kernel k[6]; for (int i = 0; i < 6; i++) k[i] = clCreateKernel(pr, nm[i], &e);
   srand(ac > 2 ? atoi(av[2]) : 1); long launches = 0, bars = 0, badr = 0, badw = 0; int firstk[6] = {0};
   for (int r = 0; r < R; r++) {
      u n = 1u << (8 + rand() % 13); int L = 4 + rand() % 60; u *h[10]; cl_mem b[10]; u wr = 0, rd = 0;
      for (int i = 0; i < NB; i++) { h[i] = malloc(n * 4); for (u j = 0; j < n; j++) h[i][j] = rand() * 31u + j; b[i] = clCreateBuffer(c, CL_MEM_COPY_HOST_PTR, n * 4, h[i], &e); }
      for (int i = 0; i < L; i++) { int kk = rand() % 6, di = rand() % NB, si = (di + 1 + rand() % (NB - 1)) % NB; u m = (rand() | 1) & 0xffff, a = rand() & 0xffff; size_t g = kk == 5 ? 64 : (rand() % 3 ? n : 64u << (rand() % 3)), l = 64; if (g > n) g = n; if (kk == 5) m = 1;
         clSetKernelArg(k[kk], 0, 8, &b[di]); clSetKernelArg(k[kk], 1, 8, &b[si]); clSetKernelArg(k[kk], 2, 4, &n); clSetKernelArg(k[kk], 3, 4, &m); clSetKernelArg(k[kk], 4, 4, &a);
         if (ooo) { if ((wr >> di | rd >> di | wr >> si) & 1) { if (!nobar) clEnqueueBarrierWithWaitList(q, 0, NULL, NULL); bars++; wr = rd = 0; } wr |= 1u << di; rd |= 1u << si; }
         if ((e = clEnqueueNDRangeKernel(q, k[kk], 1, NULL, &g, &l, 0, NULL, NULL))) { printf("enqueue %d\n", e); return 1; } cpu(kk, h[di], h[si], n, m, a, g); launches++; }
      clFinish(q); int bad = 0; u *o = malloc(n * 4); for (int i = 0; i < NB; i++) { clEnqueueReadBuffer(q, b[i], CL_TRUE, 0, n * 4, o, 0, NULL, NULL); for (u j = 0; j < n; j++) if (o[j] != h[i][j]) { bad = 1; badw++; } clReleaseMemObject(b[i]); free(h[i]); } free(o); badr += bad; }
   printf("%d rounds, %ld launches, %ld barriers: %ld rounds wrong, %ld words wrong %s\n", R, launches, ooo ? bars : launches, badr, badw, badr ? "BAD" : "ok"); return badr != 0; }
