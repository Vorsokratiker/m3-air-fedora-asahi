/* oprate: throughput per instruction type, four independent chains per lane; printed as operations per clock and core in units of 32 lanes. */
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
/* %1$d = chain */
static const struct{const char*n,*s;int f;}K[]={
 {"fma","f%d=mad(f%d,m,n1);",1},{"fadd","f%d=f%d+m;",1},{"fmul","f%d=f%d*m;",1},
 {"and (register)","u%d=u%d&(u7+0);u%d=u%d|u6;",2},{"xor","u%d=u%d^u6;",1},
 {"iadd","u%d=u%d+u6;u%d=u%d^u7;",-1},{"shift left imm","u%d=(u%d<<3)^u6;",-1},{"shift right imm","u%d=(u%d>>3)^u6;",-1},{"shift right reg","u%d=(u%d>>sh)^u6;",-1},
 {"select","u%d=u%d>u6?u7:u5;u%d=u%d^u6;",-1},{"imad","u%d=u%d*u6+u7;",1},{"imul","u%d=u%d*u6;",1},
 {"u2f (with f2u-free xor)","f%d+=convert_float(u%d^u6);",-2},{"half load unpack","f%d+=vload_half(0,(private half*)&u%d);",-3}};
int main(void){cl_platform_id p;cl_device_id d;cl_int e;clGetPlatformIDs(1,&p,0);clGetDeviceIDs(p,CL_DEVICE_TYPE_ALL,1,&d,0);cl_context x=clCreateContext(0,1,&d,0,0,&e);cl_command_queue q=clCreateCommandQueueWithProperties(x,d,0,&e);cl_mem b=clCreateBuffer(x,0,1<<16,0,&e);
 for(unsigned i=0;i<13;i++){char*s=malloc(400000),*w=s;w+=sprintf(w,"kernel void k(global uint*a,float m,float n1,uint u5,uint u6,uint u7,uint sh,int n){uint g=get_global_id(0);uint u0=g,u1=g*3,u2=g*5,u3=g*7;float f0=g,f1=g+1,f2=g+2,f3=g+3;u6^=g;u7^=g*9;u5^=g*11;m+=g;n1+=g;\nfor(int i=0;i<n;i++){\n");for(int j=0;j<64;j++){int c=j&3;w+=sprintf(w,K[i].s,c,c,c,c);w+=sprintf(w,"\n");}sprintf(w,"}\nuint t=u0^u1^u2^u3^as_uint(f0+f1+f2+f3);if(t==0x12345)a[g&1023]=t;}\n");
  const char*c=s;cl_program pr=clCreateProgramWithSource(x,1,&c,0,&e);if(clBuildProgram(pr,1,&d,"",0,0)){char l[4000];clGetProgramBuildInfo(pr,d,CL_PROGRAM_BUILD_LOG,4000,l,0);printf("%s: %s\n",K[i].n,l);continue;}cl_kernel k=clCreateKernel(pr,"k",&e);cl_float mm=.999f,nn=.5f;cl_uint v[4]={0x1234567,0x7654321,0xfedcba9,3};cl_int n=128;clSetKernelArg(k,0,8,&b);clSetKernelArg(k,1,4,&mm);clSetKernelArg(k,2,4,&nn);for(int j=0;j<4;j++)clSetKernelArg(k,3+j,4,v+j);clSetKernelArg(k,7,4,&n);
  size_t gs=16384*32,ls=128;double best=1e9;for(int t=0;t<8;t++){double s0=now();clEnqueueNDRangeKernel(q,k,1,0,&gs,&ls,0,0,0);clFinish(q);double u=now()-s0;if(u<best)best=u;}
  double steps=16384.*n*64/best/10/1.338e9;printf("%-26s %5.2f steps/clock/core  (%.2f clocks per step)%s\n",K[i].n,steps,1/steps,K[i].f==-1?"  incl. one xor":K[i].f==2?"  2 logic ops":K[i].f==-2?"  incl. xor + fadd":"");fflush(stdout);free(s);}return 0;}
