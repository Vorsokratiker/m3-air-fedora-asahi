/* gpubw SECONDS: best-known GPU read loop patterns over 256 MB, printed as GB/s each (SECONDS per pattern). ONLY=name: one pattern. */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static const char*src=
"#define E uint t=s.x^s.y^s.z^s.w; if(t==0x12345)o[g&1023]=t;}\n"
/* each 32-lane subgroup reads its own block of B bytes, lane = 16-byte column */
"#define BLK(N,B) kernel void blk##N(global const uint4*a,global uint*o){uint g=get_global_id(0),l=g&31;global const uint4*b=a+(g>>5)*(B/16)+l;uint4 s=0;for(uint j=0;j<B/512;j+=4){s^=b[j*32];s^=b[j*32+32];s^=b[j*32+64];s^=b[j*32+96];}E\n"
"BLK(4k,4096) BLK(8k,8192) BLK(16k,16384) BLK(64k,65536)\n"
/* eight independent loads in flight before use */
"#define PAR(N,B) kernel void par##N(global const uint4*a,global uint*o){uint g=get_global_id(0),l=g&31;global const uint4*b=a+(g>>5)*(B/16)+l;uint4 s=0;for(uint j=0;j<B/512;j+=8){uint4 x0=b[j*32],x1=b[j*32+32],x2=b[j*32+64],x3=b[j*32+96],x4=b[j*32+128],x5=b[j*32+160],x6=b[j*32+192],x7=b[j*32+224];s^=x0^x1^x2^x3^x4^x5^x6^x7;}E\n"
"PAR(8k,8192) PAR(16k,16384) PAR(64k,65536)\n"
/* each lane reads consecutive 64 bytes */
"kernel void lane64(global const uint4*a,global uint*o){uint g=get_global_id(0),l=g&31;global const uint4*b=a+(g>>5)*1024+l*4;uint4 s=0;for(uint j=0;j<8;j++){uint4 x0=b[j*128],x1=b[j*128+1],x2=b[j*128+2],x3=b[j*128+3];s^=x0^x1^x2^x3;}E\n"
/* only one load per 128-byte line: is the limit bytes or lines? (counts full lines) */
"kernel void line128(global const uint4*a,global uint*o){uint g=get_global_id(0),l=g&31;global const uint4*b=a+(g>>5)*4096+l*8;uint4 s=0;for(uint j=0;j<16;j+=4){s^=b[j*256];s^=b[j*256+256];s^=b[j*256+512];s^=b[j*256+768];}E\n";
int main(int c,char**v){double sec=c>1?atof(v[1]):0.5;cl_platform_id p;cl_device_id d;cl_int e;clGetPlatformIDs(1,&p,0);clGetDeviceIDs(p,CL_DEVICE_TYPE_ALL,1,&d,0);cl_context x=clCreateContext(0,1,&d,0,0,&e);cl_command_queue q=clCreateCommandQueueWithProperties(x,d,0,&e);cl_program pr=clCreateProgramWithSource(x,1,&src,0,&e);if(clBuildProgram(pr,1,&d,"",0,0)){static char l[9999];clGetProgramBuildInfo(pr,d,CL_PROGRAM_BUILD_LOG,9999,l,0);puts(l);return 1;}
 size_t by=256<<20;cl_mem a=clCreateBuffer(x,0,by,0,&e),o=clCreateBuffer(x,0,4096,0,&e);cl_uint z=7;clEnqueueFillBuffer(q,a,&z,4,0,by,0,0,0);clFinish(q);
 struct{const char*n;int b;}K[]={{"blk4k",4096},{"blk8k",8192},{"blk16k",16384},{"blk64k",65536},{"par8k",8192},{"par16k",16384},{"par64k",65536},{"lane64",16384},{"line128",65536}};
 for(int i=0;i<9;i++){if(getenv("ONLY")&&strcmp(getenv("ONLY"),K[i].n))continue;cl_kernel k=clCreateKernel(pr,K[i].n,&e);clSetKernelArg(k,0,8,&a);clSetKernelArg(k,1,8,&o);for(size_t l=32;l<=256;l*=8){size_t gs=by/K[i].b*32;double s=now();long n=0;while(now()-s<sec){for(int r=0;r<4;r++){if((e=clEnqueueNDRangeKernel(q,k,1,0,&gs,&l,0,0,0))){printf("enq %d\n",e);return 1;}n++;}clFinish(q);}printf("%-8s local %3zu %6.1f GB/s\n",K[i].n,l,n*(double)by/(now()-s)/1e9);fflush(stdout);}}return 0;}
