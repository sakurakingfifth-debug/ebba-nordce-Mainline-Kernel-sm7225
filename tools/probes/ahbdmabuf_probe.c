#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <android/hardware_buffer.h>
typedef struct { int version; int numFds; int numInts; int data[0]; } nh_t;
#define FCC(a,b,c,d) ((uint32_t)(a)|((uint32_t)(b)<<8)|((uint32_t)(c)<<16)|((uint32_t)(d)<<24))
int main(){
  setvbuf(stdout,NULL,_IONBF,0);
  AHardwareBuffer_Desc d; memset(&d,0,sizeof(d)); d.width=1080; d.height=1920; d.layers=1; d.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM; d.usage=AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE|AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER;
  AHardwareBuffer *ahb=NULL; int r=AHardwareBuffer_allocate(&d,&ahb); printf("AHB alloc rc=%d\n",r); if(r||!ahb) return 1;
  AHardwareBuffer_Desc desc; AHardwareBuffer_describe(ahb,&desc); printf("desc w=%u h=%u fmt=%u usage=%llx stride=%u layers=%u\n",desc.width,desc.height,desc.format,(unsigned long long)desc.usage,desc.stride,desc.layers);
  void *nw=dlopen("libnativewindow.so",RTLD_NOW|RTLD_GLOBAL);
  typedef const nh_t* (*gnh_t)(const AHardwareBuffer*); gnh_t gnh=(gnh_t)dlsym(nw,"AHardwareBuffer_getNativeHandle");
  const nh_t *nh=gnh?gnh(ahb):NULL; int fds[4]={-1,-1,-1,-1};
  if(nh){ printf("nh version=%d numFds=%d numInts=%d\n",nh->version,nh->numFds,nh->numInts); { char lb[256]; for(int i=0;i<nh->numFds&&i<8;i++){ char pp[64]; snprintf(pp,sizeof(pp),"/proc/self/fd/%d",nh->data[i]); ssize_t ln=readlink(pp,lb,sizeof(lb)-1); if(ln>0){lb[ln]=0; printf(" fd%d=%d -> %s\n",i,nh->data[i],lb);} else printf(" fd%d=%d -> (readlink fail)\n",i,nh->data[i]); } } for(int i=0;i<nh->numFds&&i<8;i++){fds[i]=nh->data[i];printf(" fd%d=%d",i,fds[i]);} printf("\n ints:"); for(int i=0;i<nh->numInts&&i<24;i++) printf(" %d(0x%x)",nh->data[nh->numFds+i],nh->data[nh->numFds+i]); printf("\n"); }
  { void *drm=dlopen("libdrm.so",RTLD_NOW|RTLD_GLOBAL); typedef int (*pfd_t)(int,int,uint32_t*); pfd_t pf=(pfd_t)dlsym(drm,"drmPrimeFDToHandle"); int rfd=open("/dev/dri/renderD128",O_RDWR|O_CLOEXEC); printf("drmPrimeFDToHandle=%p rfd=%d errno=%d\n",(void*)pf,rfd,rfd<0?errno:0); if(pf&&rfd>=0&&nh){ for(int i=0;i<nh->numFds&&i<4;i++){ uint32_t hh=0; errno=0; int rc=pf(rfd,nh->data[i],&hh); printf(" prime fd%d(%d) rc=%d errno=%d handle=%u\n",i,nh->data[i],rc,rc?errno:0,hh); } } if(rfd>=0) close(rfd); }
  void *h=dlopen("/system/lib64/libEGL.so",RTLD_NOW|RTLD_GLOBAL);
  typedef void* EGLDisplay; typedef void* EGLImage; typedef void* EGLClientBuffer; typedef void* EGLContext; typedef void* EGLConfig; typedef void* EGLSurface;
  typedef void* (*getd_t)(void*); typedef int (*init_t)(EGLDisplay,int*,int*); typedef EGLImage (*cimg_t)(EGLDisplay,EGLContext,unsigned int,EGLClientBuffer,const int*);
  typedef int (*geterr_t)(void); typedef void* (*gpa_t)(const char*); typedef int (*getcfg_t)(EGLDisplay,const int*,EGLConfig*,int,int*); typedef EGLContext (*cctx_t)(EGLDisplay,EGLConfig,EGLContext,const int*); typedef int (*mkcur_t)(EGLDisplay,EGLSurface,EGLSurface,EGLContext); typedef int (*bindapi_t)(unsigned int);
  getd_t pGet=(getd_t)dlsym(h,"eglGetDisplay"); init_t pInit=(init_t)dlsym(h,"eglInitialize"); cimg_t pCimg=(cimg_t)dlsym(h,"eglCreateImageKHR"); geterr_t pErr=(geterr_t)dlsym(h,"eglGetError"); gpa_t pGpa=(gpa_t)dlsym(h,"eglGetProcAddress");
  getcfg_t pCfg=(getcfg_t)dlsym(h,"eglChooseConfig"); cctx_t pCtx=(cctx_t)dlsym(h,"eglCreateContext"); mkcur_t pMk=(mkcur_t)dlsym(h,"eglMakeCurrent"); bindapi_t pBind=(bindapi_t)dlsym(h,"eglBindAPI");
  { typedef int (*qdev_t)(int,void**,int*); qdev_t q=(qdev_t)dlsym(h,"eglQueryDevicesEXT"); if(!q&&pGpa) q=(qdev_t)pGpa("eglQueryDevicesEXT"); if(q){ int nd=-1; int qok=q(0,NULL,&nd); printf("qdev ok=%d num=%d\n",qok,nd); } }
  EGLDisplay dpy=pGet(NULL); int maj=-1,min=-1; int ok=pInit(dpy,&maj,&min); printf("init=%d ver=%d.%d err=0x%x\n",ok,maj,min,pErr());
  if(!ok) return 4;
  if(pBind&&pCfg&&pCtx&&pMk){ pBind(0x30A0); int cfgattr[]={0x3033,0x0001,0x3040,0x0040,0x3038,0}; EGLConfig cfg=NULL; int nc=0; int cok=pCfg(dpy,cfgattr,&cfg,1,&nc); printf("chooseConfig ok=%d n=%d\n",cok,nc);
    if(cok&&nc){ int cxattr[]={0x3098,3,0x3038,0}; EGLContext ctx=pCtx(dpy,cfg,NULL,cxattr); if(ctx&&pMk(dpy,NULL,NULL,ctx)){ void *gl=dlopen("/system/lib64/libGLESv2.so",RTLD_NOW|RTLD_GLOBAL); typedef const char* (*gs_t)(unsigned); gs_t gp=(gs_t)dlsym(gl?gl:RTLD_DEFAULT,"glGetString"); if(gp){ printf("GL_RENDERER=%s GL_VERSION=%s\n",gp(0x1F01),gp(0x1F02)); } else printf("no glGetString\n"); } else printf("no ctx/current err=0x%x\n",pErr()); } }
  uint32_t fccs[]={FCC('A','B','2','4'),FCC('A','R','2','4'),FCC('X','B','2','4'),FCC('R','A','2','4')}; const char* fns[]={"ABGR8888","ARGB8888","XBGR8888","RGBA8888"};
  for(int fi=0; fi<2 && fi<nh->numFds; fi++){ int fd=fds[fi]; if(fd<0) continue;
    for(int i=0;i<4;i++){
      int a[]={0x3057,desc.width,0x3056,desc.height,0x3271,(int)fccs[i],0x3272,fd,0x3273,0,0x3274,(int)desc.stride,0x3038,0};
      pErr(); EGLImage img=pCimg(dpy,NULL,0x3270,(EGLClientBuffer)0,a); int e=pErr(); printf("fd%d dmabuf %s no-mod -> %p err=0x%x\n",fi,fns[i],img,e);
      if(!img){ int a2[]={0x3057,desc.width,0x3056,desc.height,0x3271,(int)fccs[i],0x3272,fd,0x3273,0,0x3274,(int)desc.stride,0x3443,0,0x3444,0,0x3038,0}; pErr(); img=pCimg(dpy,NULL,0x3270,(EGLClientBuffer)0,a2); e=pErr(); if(img||i==0) printf("fd%d dmabuf %s linear-mod -> %p err=0x%x\n",fi,fns[i],img,e); }
      if(img){ printf("DMA_BUF_IMPORT_OK %s fd%d\n",fns[i],fi); return 0; }
    }
  }
  printf("== now direct Mesa eglCreateImageKHR ==\n");
  void *mesa=dlopen("/vendor/lib64/egl/libEGL_mesa.so",RTLD_NOW|RTLD_LOCAL);
  printf("mesa_handle=%p\n",mesa);
  if(mesa){
    typedef EGLImage (*mcimg_t)(EGLDisplay,EGLContext,unsigned int,EGLClientBuffer,const int*); typedef int (*mgerr_t)(void); typedef void* (*mgpa_t)(const char*);
    mgpa_t mgpa=(mgpa_t)dlsym(mesa,"eglGetProcAddress"); mgerr_t mge=(mgerr_t)dlsym(mesa,"eglGetError");
    mcimg_t mc=(mcimg_t)(mgpa?mgpa("eglCreateImageKHR"):NULL);
    printf("mesa eglCreateImageKHR=%p eglGetError=%p\n",(void*)mc,(void*)mge);
    if(mc&&mge){
      for(int fi=0; fi<2 && fi<nh->numFds; fi++){ int fd=fds[fi]; if(fd<0) continue; for(int i=0;i<4;i++){ int a[]={0x3057,desc.width,0x3056,desc.height,0x3271,(int)fccs[i],0x3272,fd,0x3273,0,0x3274,(int)desc.stride,0x3038,0}; mge(); EGLImage img=mc(dpy,NULL,0x3270,(EGLClientBuffer)0,a); int e=mge(); printf("MESA fd%d dmabuf %s -> %p err=0x%x\n",fi,fns[i],img,e); if(img){ printf("MESA_DMA_BUF_IMPORT_OK %s fd%d\n",fns[i],fi); return 0; } } }
      void *nw2=dlopen("libnativewindow.so",RTLD_NOW|RTLD_GLOBAL); typedef void* (*ta_t)(const AHardwareBuffer*); ta_t ta=(ta_t)dlsym(nw2,"_ZN7android38AHardwareBuffer_to_ANativeWindowBufferEPK15AHardwareBuffer"); void *buf=ta?ta(ahb):NULL; printf("anwb=%p\n",buf);
      if(buf){ int na[]={0x30D2,1,0x3038,0}; mge(); EGLImage img=mc(dpy,NULL,0x3140,(EGLClientBuffer)buf,na); int e=mge(); if(img) printf("MESA_NATIVE_IMPORT_OK %p\n",img); else printf("MESA_NATIVE_IMPORT_FAIL err=0x%x\n",e); if(img) return 0; }
    }
  }
  printf("DMA_BUF_IMPORT_ALL_FAIL\n"); return 8;
}