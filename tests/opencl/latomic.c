/* Atomics on __local memory (mesa-0073) and a compare-exchange loop on a
 * volatile __global word (mesa-0074). 64 work-items in one group.
 * Build: gcc -O2 -o latomic latomic.c -lOpenCL */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <string.h>

static const char *src =
   "\n"
   "kernel void indexed(global uint *o) {\n"
   "  local uint pad[128]; local uint c[200]; local uint d[64]; local int e[64];\n"
   "  uint l = get_local_id(0);\n"
   "  pad[l] = 0xabc0 + l; pad[l + 64] = 0xdef0 + l;\n"
   "  c[l] = 0; c[l + 64] = 0; c[l + 128] = 100 + l; d[l] = l; e[l] = -5;\n"
   "  if (l < 8) c[192 + l] = 0;\n"
   "  barrier(CLK_LOCAL_MEM_FENCE);\n"
   "  uint p = (l * 5 + 3) & 63;\n"
   "  atomic_add(&c[p], l + 1);\n"
   "  uint r = atomic_add(&c[p + 128], l + 1);\n"
   "  uint n = atomic_inc(&c[192 + (l >> 3)]);\n"
   "  atomic_add(&c[(int)p - 7 + 71], 3);\n"
   "  uint w = atomic_cmpxchg(&d[p], p, l + 1000);\n"
   "  uint w2 = atomic_cmpxchg(&d[p], p, 7);\n"
   "  int m = atomic_max(&e[p], (int)l - 32);\n"
   "  barrier(CLK_LOCAL_MEM_FENCE);\n"
   "  uint q = ((l - 3) * 13) & 63;\n"
   "  uint ok = 0;\n"
   "  ok |= (c[l] == q + 1) << 0;\n"
   "  ok |= (r == 100 + p) << 1;\n"
   "  ok |= (c[l + 128] == 100 + l + q + 1) << 2;\n"
   "  ok |= (n < 8 && c[192 + (l >> 3)] == 8) << 3;\n"
   "  ok |= (c[l + 64] == 3) << 4;\n"
   "  ok |= (w == p) << 5;\n"
   "  ok |= (w2 == l + 1000 && d[l] == q + 1000) << 6;\n"
   "  ok |= (m == -5 && e[l] == max(-5, (int)q - 32)) << 7;\n"
   "  ok |= (pad[l] == 0xabc0 + l && pad[l + 64] == 0xdef0 + l) << 8;\n"
   "  o[l] = ok;\n"
   "}\n"
   "kernel void cas(global uint *o) {\n"
   "  local uint c; uint l = get_local_id(0);\n"
   "  if (l == 0) c = 1;\n"
   "  barrier(CLK_LOCAL_MEM_FENCE);\n"
   "  uint old = c; for (int t = 0; t < 2000; t++) { uint w = atomic_cmpxchg(&c, old, old + 3); if (w == old) break; old = w; }\n"
   "  barrier(CLK_LOCAL_MEM_FENCE);\n"
   "  o[l] = c;\n"
   "}\n"
   "kernel void six(global uint *o) {\n"
   "  local uint c[8]; uint l = get_local_id(0);\n"
   "  if (l < 8) c[l] = 1000 * (l + 1);\n"
   "  barrier(CLK_LOCAL_MEM_FENCE);\n"
   "  uint a = atomic_add(&c[0], 1u), b = atomic_add(&c[1], 1u), d = atomic_add(&c[2], 1u), e = atomic_add(&c[3], 1u), f = atomic_add(&c[4], 1u), g = atomic_add(&c[5], 1u);\n"
   "  uint ok = (a - 1000 < 64) + 2*(b - 2000 < 64) + 4*(d - 3000 < 64) + 8*(e - 4000 < 64) + 16*(f - 5000 < 64) + 32*(g - 6000 < 64);\n"
   "  o[l] = ok;\n"
   "}\n"
   "kernel void ret(global uint *o) {\n"
   "  local uint c;\n"
   "  uint l = get_local_id(0);\n"
   "  if (l == 0) c = 0;\n"
   "  barrier(CLK_LOCAL_MEM_FENCE);\n"
   "  uint r = atomic_add(&c, 1u);\n"
   "  barrier(CLK_LOCAL_MEM_FENCE);\n"
   "  o[l] = r;\n"
   "}\n"
   "kernel void gcas(global uint *o) {\n"
   "  uint l = get_global_id(0);\n"
   "  volatile global uint *c = o + 63;\n"
   "  if (l < 63) {\n"
   "  uint old, orig;\n"
   "  do { orig = c[0]; old = atomic_cmpxchg(&c[0], orig, orig + l + 2); } while (old != orig);\n"
   "  o[l] = old - 0xdeadbeefu; }\n"
   "}\n";

static int check(const char *name, const cl_uint *o)
{
   unsigned bad = 0;
   if (!strcmp(name, "ret")) { /* the returned values are 0..63, each once */
      cl_ulong seen = 0;
      for (int i = 0; i < 64; i++)
         if (o[i] < 64)
            seen |= 1ull << o[i];
      return seen == ~0ull;
   }
   if (!strcmp(name, "gcas")) /* 63 items add l + 2 to the last word */
      return o[63] == 0xdeadbeefu + 63 * 62 / 2 + 63 * 2;
   cl_uint want = !strcmp(name, "indexed") ? 511 : !strcmp(name, "cas") ? 193 : 63;
   for (int i = 0; i < 64; i++)
      bad += o[i] != want;
   return !bad;
}

int main(void)
{
   cl_platform_id p; cl_device_id d; cl_int e; size_t n = 64; int fail = 0;
   if (clGetPlatformIDs(1, &p, NULL) ||
       clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL)) {
      puts("no OpenCL device");
      return 77;
   }
   cl_context c = clCreateContext(NULL, 1, &d, NULL, NULL, &e);
   cl_command_queue q = clCreateCommandQueueWithProperties(c, d, NULL, &e);
   cl_program pr = clCreateProgramWithSource(c, 1, &src, NULL, &e);
   if (clBuildProgram(pr, 1, &d, "", NULL, NULL)) {
      puts("build failed");
      return 1;
   }
   static const char *names[] = {"indexed", "cas", "six", "ret", "gcas"};
   for (int t = 0; t < 5; t++) {
      cl_uint o[64];
      for (int i = 0; i < 64; i++)
         o[i] = 0xdeadbeefu;
      cl_kernel k = clCreateKernel(pr, names[t], &e);
      cl_mem b = clCreateBuffer(c, CL_MEM_READ_WRITE | CL_MEM_COPY_HOST_PTR, sizeof o, o, &e);
      clSetKernelArg(k, 0, sizeof b, &b);
      int ok = !clEnqueueNDRangeKernel(q, k, 1, NULL, &n, &n, 0, NULL, NULL) &&
               !clEnqueueReadBuffer(q, b, CL_TRUE, 0, sizeof o, o, 0, NULL, NULL) &&
               check(names[t], o);
      printf("%-8s %s\n", names[t], ok ? "ok" : "FAIL");
      fail |= !ok;
      clReleaseMemObject(b);
      clReleaseKernel(k);
   }
   return fail;
}
