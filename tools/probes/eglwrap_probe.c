#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <android/hardware_buffer.h>
#define EGL_NATIVE_BUFFER_ANDROID 0x3140
#define EGL_IMAGE_PRESERVED_KHR 0x30D2
#define EGL_EXTENSIONS 0x3055
#define EGL_VENDOR 0x3053
#define EGL_VERSION 0x3054
int main(){
  setvbuf(stdout,NULL,_IONBF,0);
  printf("== eglwrap_probe ==\n");
  { int tfd=open("/dev/dri/renderD128",O_RDWR|O_CLOEXEC); printf("open renderD128 fd=%d errno=%d\n",tfd,tfd<0?errno:0); if(tfd>=0) close(tfd); }
  AHardwareBuffer_Desc d; memset(&d,0,sizeof(d)); d.width=1080; d.height=1920; d.layers=1; d.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM; d.usage=AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE|AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER;
  AHardwareBuffer *ahb=NULL; int r=AHardwareBuffer_allocate(&d,&ahb); printf("AHB alloc rc=%d %p\n",r,(void*)ahb); if(r||!ahb) return 1;
  void *h=dlopen("/system/lib64/libEGL.so",RTLD_NOW|RTLD_GLOBAL); if(!h){ printf("libEGL dlfail %s\n",dlerror()); return 2; }
  typedef void* EGLDisplay; typedef void* EGLContext; typedef void* EGLSurface; typedef void* EGLConfig; typedef void* EGLImage; typedef void* EGLClientBuffer;
  typedef void* (*getd_t)(void*); typedef int (*init_t)(EGLDisplay,int*,int*); typedef const char* (*qs_t)(EGLDisplay,int);
  typedef void* (*gncb_t)(const AHardwareBuffer*); typedef EGLImage (*cimg_t)(EGLDisplay,EGLContext,unsigned int,EGLClientBuffer,const int*);
  typedef int (*geterr_t)(void); typedef int (*getcfg_t)(EGLDisplay,const int*,EGLConfig*,int,int*);
  typedef EGLContext (*cctx_t)(EGLDisplay,EGLConfig,EGLContext,const int*); typedef int (*mkcur_t)(EGLDisplay,EGLSurface,EGLSurface,EGLContext);
  typedef int (*bindapi_t)(unsigned int); typedef void* (*glgpa_t)(const char*);
  getd_t pGet=(getd_t)dlsym(h,"eglGetDisplay"); init_t pInit=(init_t)dlsym(h,"eglInitialize"); qs_t pQ=(qs_t)dlsym(h,"eglQueryString");
  gncb_t pGn=(gncb_t)dlsym(h,"eglGetNativeClientBufferANDROID"); cimg_t pCimg=(cimg_t)dlsym(h,"eglCreateImageKHR"); geterr_t pErr=(geterr_t)dlsym(h,"eglGetError");
  getcfg_t pCfg=(getcfg_t)dlsym(h,"eglChooseConfig"); cctx_t pCtx=(cctx_t)dlsym(h,"eglCreateContext"); mkcur_t pMk=(mkcur_t)dlsym(h,"eglMakeCurrent"); bindapi_t pBind=(bindapi_t)dlsym(h,"eglBindAPI");
  printf("sym get=%p init=%p gncb=%p cimg=%p\n",(void*)pGet,(void*)pInit,(void*)pGn,(void*)pCimg);
  if(!pGet||!pInit||!pGn||!pCimg){ printf("missing sym\n"); return 3; }
  { typedef int (*qdev_t)(int,void**,int*); qdev_t q=(qdev_t)dlsym(h,"eglQueryDevicesEXT"); if(!q) q=(qdev_t)dlsym(h,"eglQueryDevicesEXT"); if(!q){ typedef void* (*gpa_t)(const char*); gpa_t gpa=(gpa_t)dlsym(h,"eglGetProcAddress"); if(gpa) q=(qdev_t)gpa("eglQueryDevicesEXT"); } if(q){ int nd=-1; int qok=q(0,NULL,&nd); printf("eglQueryDevicesEXT=%p ok=%d num=%d err=0x%x\n",(void*)q,qok,nd,pErr()); } else printf("no eglQueryDevicesEXT in wrapper\n"); }
  EGLDisplay dpy=pGet(NULL); int maj=-1,min=-1; int ok=pInit(dpy,&maj,&min); printf("dpy=%p init ok=%d ver=%d.%d err=0x%x\n",dpy,ok,maj,min,pErr());
  if(!ok) return 4;
  printf("VENDOR=%s VERSION=%s\n",pQ(dpy,EGL_VENDOR),pQ(dpy,EGL_VERSION));
  /* get renderer string: bind GLES + config + context + make current */
  if(pBind&&pCfg&&pCtx&&pMk){
    pBind(0x30A0 /*EGL_OPENGL_ES_API*/);
    int cfgattr[]={0x3033 /*SURFACE_TYPE*/,0x0001 /*PBUFFER_BIT*/,0x3040 /*RENDERABLE_TYPE*/,0x0040 /*ES3_BIT_KHR*/,0x3038,0};
    EGLConfig cfg=NULL; int nc=0; int cok=pCfg(dpy,cfgattr,&cfg,1,&nc); printf("chooseConfig ok=%d n=%d err=0x%x\n",cok,nc,pErr());
    if(cok&&nc){ int cxattr[]={0x3098 /*CONTEXT_CLIENT_VERSION*/,3,0x3038,0}; EGLContext ctx=pCtx(dpy,cfg,NULL,cxattr); printf("ctx=%p err=0x%x\n",ctx,pErr());
      if(ctx && pMk(dpy,NULL,NULL,ctx)){ void *gl=dlopen("/system/lib64/libGLESv2.so",RTLD_NOW|RTLD_GLOBAL); glgpa_t gp=(glgpa_t)dlsym(gl?gl:RTLD_DEFAULT,"glGetString"); if(!gp && gl) gp=(glgpa_t)dlsym(gl,"glGetString"); printf("glGetString=%p\n",(void*)gp); if(gp){ const char* ren=(const char*)gp((void*)0x1F01); const char* ver=(const char*)gp((void*)0x1F02); printf("GL_RENDERER=%s\nGL_VERSION=%s\n",ren?ren:"(null)",ver?ver:"(null)"); } }
    }
  }
  void* anwb=pGn(ahb); printf("eglGetNativeClientBufferANDROID=%p\n",anwb);
  int attribs[]={EGL_IMAGE_PRESERVED_KHR,1,0x3038,0};
  if(anwb){ EGLImage img=pCimg(dpy,NULL,EGL_NATIVE_BUFFER_ANDROID,(EGLClientBuffer)anwb,attribs); printf("eglCreateImageKHR -> %p err=0x%x\n",img,pErr()); if(img){ printf("CREATE_IMAGE_OK\n"); return 0; } }
  printf("CREATE_IMAGE_FAIL\n"); return 8;
}