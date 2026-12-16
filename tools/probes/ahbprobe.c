#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
#include <android/hardware_buffer.h>

typedef void* EGLDisplay; typedef void* EGLContext; typedef void* EGLSurface; typedef void* EGLImage; typedef int EGLint; typedef unsigned int EGLenum; typedef void* EGLClientBuffer; typedef void* EGLConfig; typedef int EGLBoolean;
#define EGL_NO_CONTEXT ((EGLContext)0)
#define EGL_NO_DISPLAY ((EGLDisplay)0)
#define EGL_DEFAULT_DISPLAY ((void*)0)
#define EGL_TRUE 1
#define EGL_NATIVE_BUFFER_ANDROID 0x3140
#define EGL_IMAGE_PRESERVED_KHR 0x30D2
#define EGL_EXTENSIONS 0x3055
#define EGL_VENDOR 0x3053
#define EGL_VERSION 0x3054
#define EGL_SUCCESS 0x3000

int main(int argc, char** argv) {
  const char* eglpath = (argc>1)?argv[1]:"libEGL_mesa.so";
  printf("== ahbprobe: egl=%s ==\n", eglpath);
  AHardwareBuffer_Desc d;
  memset(&d,0,sizeof(d));
  d.width=1080; d.height=1920; d.layers=1; d.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
  d.usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER;
  AHardwareBuffer* ahb=NULL;
  int r=AHardwareBuffer_allocate(&d,&ahb);
  printf("AHB allocate rc=%d ptr=%p\n",r,(void*)ahb);
  if(r||!ahb) return 1;
  AHardwareBuffer_Desc out; AHardwareBuffer_describe(ahb,&out);
  printf("AHB desc w=%u h=%u fmt=%u usage=%llx stride=%u\n",out.width,out.height,out.format,(unsigned long long)out.usage,out.stride);
  void* nw=dlopen("libnativewindow.so",RTLD_NOW|RTLD_GLOBAL);
  if(!nw) { printf("dlopen nativewindow fail %s\n",dlerror()); return 2; }
  typedef void* (*to_anwb_t)(const AHardwareBuffer*);
  to_anwb_t to_anwb=(to_anwb_t)dlsym(nw,"_ZN7android38AHardwareBuffer_to_ANativeWindowBufferEPK15AHardwareBuffer");
  if(!to_anwb) to_anwb=(to_anwb_t)dlsym(nw,"_ZN7android38AHardwareBuffer_to_ANativeWindowBufferEP15AHardwareBuffer");
  printf("to_ANativeWindowBuffer=%p\n",(void*)to_anwb);
  void* buf = to_anwb ? to_anwb(ahb) : NULL;
  printf("ANativeWindowBuffer=%p\n",buf);
  if(buf){ int *hdr=(int*)buf; printf("ANWB hdr: magic=0x%x version=0x%x(%d) width=%d height=%d stride=%d format=%d\\n", hdr[0],hdr[1],hdr[1],hdr[4],hdr[5],hdr[6],hdr[7]); }
  void *sysE=dlopen("/system/lib64/libEGL.so",RTLD_NOW|RTLD_LOCAL);
  if(sysE){ typedef void* (*gncb_t)(const AHardwareBuffer*); gncb_t gn=(gncb_t)dlsym(sysE,"eglGetNativeClientBufferANDROID"); printf("system eglGetNativeClientBufferANDROID=%p -> %p\\n",(void*)gn, gn?gn(ahb):0); }
  void* h=dlopen(eglpath,RTLD_NOW|RTLD_LOCAL);
  if(!h){ printf("dlopen EGL fail: %s\n",dlerror()); return 3; }
  typedef EGLDisplay (*eglGetDisplay_t)(void*);
  typedef EGLBoolean (*eglInitialize_t)(EGLDisplay,EGLint*,EGLint*);
  typedef const char* (*eglQueryString_t)(EGLDisplay,EGLint);
  typedef EGLint (*eglGetError_t)(void);
  typedef EGLImage (*eglCreateImageKHR_t)(EGLDisplay,EGLContext,EGLenum,EGLClientBuffer,const EGLint*);
  typedef EGLBoolean (*eglDestroyImageKHR_t)(EGLDisplay,EGLImage);
  typedef void* (*eglGetProcAddress_t)(const char*);
  eglGetDisplay_t pGetDisplay=(eglGetDisplay_t)dlsym(h,"eglGetDisplay");
  eglInitialize_t pInit=(eglInitialize_t)dlsym(h,"eglInitialize");
  eglQueryString_t pQuery=(eglQueryString_t)dlsym(h,"eglQueryString");
  eglGetError_t pGetError=(eglGetError_t)dlsym(h,"eglGetError");
  eglGetProcAddress_t pGPA=(eglGetProcAddress_t)dlsym(h,"eglGetProcAddress");
  printf("eglGetDisplay=%p eglInitialize=%p eglGetProcAddress=%p\n",(void*)pGetDisplay,(void*)pInit,(void*)pGPA);
  if(!pGetDisplay||!pInit){ printf("missing egl entry\n"); return 4; }
  { typedef int (*qdev_t)(int, void**, int*); qdev_t q=(qdev_t)dlsym(h,"eglQueryDevicesEXT"); if(!q && pGPA) q=(qdev_t)pGPA("eglQueryDevicesEXT"); if(q){ int nd=-1; int qok=q(0,NULL,&nd); printf("eglQueryDevicesEXT ok=%d num=%d err=0x%x\\n",qok,nd,pGetError()); } else printf("no eglQueryDevicesEXT\\n"); }
  EGLDisplay dpy=pGetDisplay(EGL_DEFAULT_DISPLAY);
  printf("dpy=%p err=0x%x\\n",dpy,pGetError());
  EGLint maj=-1,min=-1; EGLBoolean ok=pInit(dpy,&maj,&min);
  printf("eglInitialize ok=%d ver=%d.%d err=0x%x\n",ok,maj,min,pGetError());
  if(!ok) return 5;
  const char* ex=pQuery(dpy,EGL_EXTENSIONS); printf("EGL_EXTENSIONS=%s\n",ex?ex:"(null)");
  printf("EGL_VENDOR=%s EGL_VERSION=%s\n",pQuery(dpy,EGL_VENDOR),pQuery(dpy,EGL_VERSION));
  { typedef const char* (*qdn_t)(void*); qdn_t qdn=(qdn_t)dlsym(h,"eglQueryDriverName"); if(!qdn && pGPA) qdn=(qdn_t)pGPA("eglQueryDriverName"); const char* dn=qdn?qdn(dpy):NULL; printf("driverName=%s\\n", dn?dn:"(null)"); }
  eglCreateImageKHR_t pCreate=(eglCreateImageKHR_t)(pGPA?pGPA("eglCreateImageKHR"):dlsym(h,"eglCreateImageKHR"));
  eglDestroyImageKHR_t pDestroy=(eglDestroyImageKHR_t)(pGPA?pGPA("eglDestroyImageKHR"):dlsym(h,"eglDestroyImageKHR"));
  printf("eglCreateImageKHR=%p eglDestroyImageKHR=%p\n",(void*)pCreate,(void*)pDestroy);
  if(!pCreate){ printf("no eglCreateImageKHR\n"); return 6; }
  if(!buf){ printf("no ANWB conversion\n"); return 7; }
  EGLint attribs[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, 0x3038 /*EGL_NONE*/, 0 };
  pGetError();
  EGLImage img=pCreate(dpy,EGL_NO_CONTEXT,EGL_NATIVE_BUFFER_ANDROID,(EGLClientBuffer)buf,attribs);
  EGLint err=pGetError();
  printf("eglCreateImageKHR(attribs) -> img=%p err=0x%x\n",(void*)img,err);
  if(img){ printf("CREATE_IMAGE_OK\n"); if(pDestroy) pDestroy(dpy,img); return 0; }
  EGLint none[] = { 0x3038, 0 };
  img=pCreate(dpy,EGL_NO_CONTEXT,EGL_NATIVE_BUFFER_ANDROID,(EGLClientBuffer)buf,none);
  err=pGetError();
  printf("eglCreateImageKHR(no attribs) -> img=%p err=0x%x\n",(void*)img,err);
  if(img){ printf("CREATE_IMAGE_OK_NOATTRIBS\n"); if(pDestroy) pDestroy(dpy,img); return 0; }
  printf("CREATE_IMAGE_FAIL\n"); return 8;
}