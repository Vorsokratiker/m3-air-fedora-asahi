/* xgrab NAME OUT.ppm: the contents of the X window whose title contains NAME, or of the size WxH */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <string.h>
static Window find(Display *d, Window w, const char *n){ char *s=0; if(XFetchName(d,w,&s)&&s&&strstr(s,n)) return w; int W,H; XWindowAttributes a; if(sscanf(n,"%dx%d",&W,&H)==2&&XGetWindowAttributes(d,w,&a)&&a.width==W&&a.height==H&&a.map_state==IsViewable&&a.class==InputOutput) return w; Window r,p,*c=0; unsigned k=0; Window f=0; if(XQueryTree(d,w,&r,&p,&c,&k)) for(unsigned i=0;i<k&&!f;i++) f=find(d,c[i],n); return f;}
static int e(Display*d,XErrorEvent*x){return 0;}
int main(int c,char**v){Display*d=XOpenDisplay(0);if(!d)return 2;XSetErrorHandler(e);Window w=find(d,DefaultRootWindow(d),v[1]);if(!w){puts("no window");return 1;}if(c>3){Window r,q,*k=0;unsigned n=0;XQueryTree(d,w,&r,&q,&k,&n);printf("%u children ",n);if(n)w=k[n-1];}XWindowAttributes a;XGetWindowAttributes(d,w,&a);XImage*i=XGetImage(d,w,0,0,a.width,a.height,AllPlanes,ZPixmap);if(!i){puts("no image");return 1;}FILE*f=fopen(v[2],"wb");fprintf(f,"P6 %d %d 255\n",a.width,a.height);for(int y=0;y<a.height;y++)for(int x=0;x<a.width;x++){unsigned long p=XGetPixel(i,x,y);fputc(p>>16,f);fputc(p>>8,f);fputc(p,f);}fclose(f);printf("%dx%d\n",a.width,a.height);}
