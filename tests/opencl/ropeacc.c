/* ropeacc: error of cos/sin of rope angles with native_* functions (mode 1) and the library ones (mode 0), positions 0..32767. */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
static const char *src =
"kernel void k(global float2 *o, int nd, float base, int p0) { int i = get_global_id(0), p = p0 + get_global_id(1); float inv = -1.f/nd; int iw = 2*i;\n"
"#if N\n float t = (float)p * native_exp2(inv*iw*native_log2(base)); o[get_global_id(1)*(nd/2)+i] = (float2)(native_cos(t), native_sin(t));\n"
"#else\n float t = (float)p * pow(base, inv*iw); o[get_global_id(1)*(nd/2)+i] = (float2)(cos(t), sin(t));\n#endif\n}\n";
int main(void) {
   cl_platform_id p; cl_device_id d; cl_int e; clGetPlatformIDs(1, &p, NULL); clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL);
   cl_context c = clCreateContext(NULL, 1, &d, NULL, NULL, &e); cl_command_queue q = clCreateCommandQueueWithProperties(c, d, NULL, &e);
   int nd = 128, B = 1024; float base = 1e6f; size_t sz = (size_t)B * nd/2 * 8; float *o = malloc(sz);
   cl_mem O = clCreateBuffer(c, CL_MEM_READ_WRITE, sz, NULL, &e);
   for (int m = 0; m < 2; m++) {
      cl_program pr = clCreateProgramWithSource(c, 1, &src, NULL, &e);
      if (clBuildProgram(pr, 1, &d, m ? "-DN=1 -cl-fast-relaxed-math -cl-mad-enable" : "-DN=0 -cl-fast-relaxed-math -cl-mad-enable", NULL, NULL)) { puts("build"); return 1; }
      cl_kernel k = clCreateKernel(pr, "k", &e);
      for (int b = 0; b < 32; b = b ? b*2 + (b == 16 ? 0 : 0) : 1) { int b0 = b == 16 ? 31 : b, p0 = b0*B;
         clSetKernelArg(k, 0, sizeof O, &O); clSetKernelArg(k, 1, 4, &nd); clSetKernelArg(k, 2, 4, &base); clSetKernelArg(k, 3, 4, &p0);
         size_t g[2] = {nd/2, B}; if (clEnqueueNDRangeKernel(q, k, 2, NULL, g, NULL, 0, NULL, NULL)) { puts("enqueue"); return 1; }
         clEnqueueReadBuffer(q, O, CL_TRUE, 0, sz, o, 0, NULL, NULL);
         double mx = 0, sq = 0;
         for (int y = 0; y < B; y++) for (int i = 0; i < nd/2; i++) { double t = (p0+y) * pow(base, -2.0*i/nd), a = fabs(o[2*(y*nd/2+i)] - cos(t)), s = fabs(o[2*(y*nd/2+i)+1] - sin(t)); if (s > a) a = s; if (a > mx) mx = a; sq += a*a; }
         printf("%s positions %5d..%5d: max error %.2e, rms %.2e\n", m ? "native " : "library", p0, p0+B-1, mx, sqrt(sq/(B*nd/2))); }
   }
}
