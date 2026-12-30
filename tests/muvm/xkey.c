/* xkey NAME KEY...: send keys (X keysym names) to the window whose title contains NAME only; =N waits N ms */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static Window find(Display *d, Window w, const char *n){ char *s=0; if(XFetchName(d,w,&s)&&s&&strstr(s,n)) return w; Window r,p,*c=0; unsigned k=0; Window f=0; if(XQueryTree(d,w,&r,&p,&c,&k)) for(unsigned i=0;i<k&&!f;i++) f=find(d,c[i],n); return f;}
static int e(Display*d,XErrorEvent*x){return 0;}
int main(int c,char**v){Display*d=XOpenDisplay(0);if(!d)return 2;XSetErrorHandler(e);Window w=find(d,DefaultRootWindow(d),v[1]);if(!w){puts("no window");return 1;}
 for(int i=2;i<c;i++){ if(v[i][0]=='='){XSync(d,0);usleep(atoi(v[i]+1)*1000);continue;} KeySym k=XStringToKeysym(v[i]); if(!k){printf("no key %s\n",v[i]);return 1;}
  XKeyEvent x={.display=d,.window=w,.root=DefaultRootWindow(d),.time=CurrentTime,.same_screen=1,.keycode=XKeysymToKeycode(d,k)};
  x.type=KeyPress;XSendEvent(d,w,1,KeyPressMask,(XEvent*)&x);XSync(d,0);usleep(120000);x.type=KeyRelease;XSendEvent(d,w,1,KeyReleaseMask,(XEvent*)&x);XSync(d,0);usleep(200000);} XCloseDisplay(d);}
