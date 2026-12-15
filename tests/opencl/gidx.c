/* gidx: global pointer indexing against the CPU: signed/unsigned/64-bit indices, negative values, 32-bit wrap,
 * constant offsets, all element types, loads and stores. Base pointer sits in the middle of the buffer. */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define N 4096
int main(void) {
   cl_platform_id p; cl_device_id d; cl_int e; clGetPlatformIDs(1, &p, NULL); clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL);
   cl_context c = clCreateContext(NULL, 1, &d, NULL, NULL, &e); cl_command_queue q = clCreateCommandQueueWithProperties(c, d, NULL, &e);
   static const struct { const char *t; int sz; } T[] = {{"uchar", 1}, {"ushort", 2}, {"uint", 4}, {"uint2", 8}, {"uint4", 16}, {"ulong", 8}};
   static const struct { const char *name, *expr; } X[] = {
      {"int var", "j"}, {"int var+3", "j + 3"}, {"int var-5", "j - 5"}, {"p+j+7", "j) + 7 + (0"}, {"int mul", "j * 2"}, {"int neg", "-j"}, {"long", "(long)j"}, {"long-9", "(long)j - 9"},
      {"uint", "(uint)(j + 2000)"}, {"uint wrap", "(uint)(j * 2 + 5000u) % 2000u"}, {"uint sub wrap", "(uint)j + 4294966296u + 2000u"}, {"short", "(short)j"}, {"char", "(char)j"}, {"uchar", "(uchar)j"}, {"ushort&", "(ushort)(j & 1023)"}, {"long char", "(long)(char)j * 3 + 1"}, {"loop", "j + k"}, {"const only", "11"}, {"big const", "1900"}};
   static unsigned char H[N * 16 * 2], O[N * 16 * 2], R[N * 16 * 2]; for (size_t i = 0; i < sizeof H; i++) H[i] = rand() >> 5;
   int bad = 0, runs = 0;
   for (int t = 0; t < 6; t++) for (int x = 0; x < (int)(sizeof X / sizeof *X); x++) for (int st = 0; st < 2; st++) {
      char src[2048]; int half = N;
      snprintf(src, sizeof src, "kernel void f(global %s *buf, global int *idx, global %s *out, int k) { size_t i = get_global_id(0); int j = idx[i]; global %s *p = buf + %d; %s }",
               T[t].t, T[t].t, T[t].t, half, st ? "*(IDX) = out[i];" : "out[i] = *(IDX);");
      char body[256], src2[4096]; snprintf(body, sizeof body, "(p + (%s))", X[x].expr);
      char *m = strstr(src, "IDX"); *m = 0; snprintf(src2, sizeof src2, "%s%s%s", src, body, m + 3);
      const char *sp = src2; cl_program pr = clCreateProgramWithSource(c, 1, &sp, NULL, &e); if (clBuildProgram(pr, 1, &d, "", NULL, NULL)) { printf("build: %s\n", src2); return 1; }
      cl_kernel k = clCreateKernel(pr, "f", &e); int J[900]; for (int i = 0; i < 900; i++) J[i] = i - 450;
      for (size_t i = 0; i < sizeof O; i++) O[i] = rand() >> 5;
      cl_mem B = clCreateBuffer(c, CL_MEM_COPY_HOST_PTR, sizeof H, H, &e), I = clCreateBuffer(c, CL_MEM_COPY_HOST_PTR, sizeof J, J, &e), W = clCreateBuffer(c, CL_MEM_COPY_HOST_PTR, sizeof O, O, &e);
      int kk = 5; clSetKernelArg(k, 0, 8, &B); clSetKernelArg(k, 1, 8, &I); clSetKernelArg(k, 2, 8, &W); clSetKernelArg(k, 3, 4, &kk);
      size_t g = (st && x >= 17) ? 1 : (st && x >= 12 && x <= 15) ? 128 : 900; e = clEnqueueNDRangeKernel(q, k, 1, NULL, &g, NULL, 0, NULL, NULL); if (e) { printf("run %d\n", e); return 1; }
      static unsigned char want[sizeof H]; memcpy(want, st ? H : O, sizeof H);
      for (int i = 0; i < (int)g; i++) { int j = J[i]; int64_t v[] = {j, j + 3, j - 5, j + 7, j * 2, -j, j, j - 9, (uint32_t)(j + 2000), (uint32_t)(j * 2 + 5000u) % 2000u, (uint32_t)((uint32_t)j + 4294966296u + 2000u), j, (int8_t)j, (uint8_t)j, j & 1023, (int8_t)j * 3 + 1, j + 5, 11, 1900};
         if (st) memcpy(want + (half + v[x]) * T[t].sz, O + i * T[t].sz, T[t].sz); else memcpy(want + i * T[t].sz, H + (half + v[x]) * T[t].sz, T[t].sz); }
      clEnqueueReadBuffer(q, st ? B : W, CL_TRUE, 0, sizeof R, R, 0, NULL, NULL); runs++;
      if (memcmp(R, want, sizeof R)) { int n = 0; for (size_t i = 0; i < sizeof R; i++) n += R[i] != want[i]; printf("WRONG %-7s %-14s %s: %d bytes\n", T[t].t, X[x].name, st ? "store" : "load", n); bad++; }
      clReleaseMemObject(B); clReleaseMemObject(I); clReleaseMemObject(W); clReleaseKernel(k); clReleaseProgram(pr);
   }
   printf("%d cases, %d wrong\n", runs, bad); return bad != 0;
}
