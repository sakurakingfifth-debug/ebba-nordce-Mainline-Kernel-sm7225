#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
#include <unistd.h>
#include <android/hardware_buffer.h>
typedef struct { int version; int numFds; int numInts; int data[0]; } nh_t;
#define FCC(a,b,c,d) ((uint32_t)(a)|((uint32_t)(b)<<8)|((uint32_t)(c)<<16)|((uint32_t)(d)<<24))
typedef void* EGLDisplay; typedef void* EGLImage; typedef void* EGLClientBuffer; typedef void* EGLContext; typedef void* EGLConfig; typedef void* EGLSurface;
static EGLDisplay dpy; static EGLImage (*pCimg)(EGLDisplay,EGLContext,unsigned int,EGLClientBuffer,const int*); static int (*pErr)(void);
typedef int (*getcfg_t)(EGLDisplay,const int*,EGLConfig*,int,int*); typedef EGLContext (*cctx_t)(EGLDisplay,EGLConfig,EGLContext,const int*); typedef int (*mkcur_t)(EGLDisplay,EGLSurface,EGLSurface,EGLContext); typedef int (*bindapi_t)(unsigned int);
static const nh_t* (*gnh)(const AHardwareBuffer*);
static void testone(const char* name,int w,int h,uint64_t usage){
  AHardwareBuffer_Desc d; memset(&d,0,sizeof(d)); d.width=w; d.height=h; d.layers=1; d.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM; d.usage=usage;
  AHardwareBuffer *ahb=NULL; int r=AHardwareBuffer_allocate(&d,&ahb); if(r||!ahb){printf("%s: alloc fail %d\n",name,r);return;}
  AHardwareBuffer_Desc desc; AHardwareBuffer_describe(ahb,&desc); const nh_t *nh=gnh?gnh(ahb):NULL; int fd=-1; if(nh&&nh->numFds>0) fd=nh->data[0];
  printf("== %s: %ux%u stride=%u usage=%llx fd=%d -> ",name,desc.width,desc.height,desc.stride,(unsigned long long)desc.usage,fd);
  uint32_t fccs[]={FCC('A','B','2','4'),FCC('A','R','2','4'),FCC('X','B','2','4'),FCC('X','R','2','4'),FCC('R','X','2','4'),FCC('B','X','2','4')}; const char* fn[]={"AB24","AR24","XB24","XR24","RX24","BX24"}; int any=0;
  for(int i=0;i<6;i++){ int a[]={0x3057,desc.width,0x3056,desc.height,0x3271,(int)fccs[i],0x3272,fd,0x3273,0,0x3274,(int)desc.stride,0x3443,0,0x3444,0,0x3038,0}; pErr(); EGLImage img=pCimg(dpy,NULL,0x3270,(EGLClientBuffer)0,a); int e=pErr(); if(img){ printf("%s:OK ",fn[i]); any=1; } else if(i==0) printf("AB24 err=0x%x ",e); }
  /* native buffer import via wrapper eglGetNativeClientBufferANDROID -> anwb -> eglCreateImageKHR(0x3140) */
  { typedef void* (*gncb_t)(const AHardwareBuffer*); typedef void* (*ta_t)(const AHardwareBuffer*); static gncb_t pGn=NULL; static ta_t pTa=NULL; static int tried=0;
    if(!tried){ tried=1; void *hh=dlopen("/system/lib64/libEGL.so",RTLD_NOW|RTLD_GLOBAL); pGn=(gncb_t)dlsym(hh,"eglGetNativeClientBufferANDROID"); void *nw2=dlopen("libnativewindow.so",RTLD_NOW|RTLD_GLOBAL); pTa=(ta_t)dlsym(nw2,"_ZN7android38AHardwareBuffer_to_ANativeWindowBufferEPK15AHardwareBuffer"); }
    void *anwb = pTa?pTa(ahb):NULL; void *cbuf = pGn?pGn(ahb):NULL; if(cbuf && anwb){ int na[]={0x30D2,1,0x3038,0}; pErr(); EGLImage ni=pCimg(dpy,NULL,0x3140,(EGLClientBuffer)cbuf,na); printf(" native=%s(err=0x%x)", ni?"OK":"FAIL",pErr()); } else printf(" native=(no buf)"); }
  printf(any?"\n":"NONE\n"); AHardwareBuffer_release(ahb);
}
int main(){
  setvbuf(stdout,NULL,_IONBF,0);
  void *nw=dlopen("libnativewindow.so",RTLD_NOW|RTLD_GLOBAL); gnh=(const nh_t*(*)(const AHardwareBuffer*))dlsym(nw,"AHardwareBuffer_getNativeHandle");
  void *h=dlopen("/system/lib64/libEGL.so",RTLD_NOW|RTLD_GLOBAL);
  typedef void* (*getd_t)(void*); typedef int (*init_t)(EGLDisplay,int*,int*); typedef void* (*gpa_t)(const char*);
  getd_t pGet=(getd_t)dlsym(h,"eglGetDisplay"); init_t pInit=(init_t)dlsym(h,"eglInitialize"); gpa_t pGpa=(gpa_t)dlsym(h,"eglGetProcAddress"); pCimg=(EGLImage(*)(EGLDisplay,EGLContext,unsigned int,EGLClientBuffer,const int*))dlsym(h,"eglCreateImageKHR"); pErr=(int(*)(void))dlsym(h,"eglGetError");
  { typedef int (*qdev_t)(int,void**,int*); qdev_t q=(qdev_t)dlsym(h,"eglQueryDevicesEXT"); if(!q&&pGpa) q=(qdev_t)pGpa("eglQueryDevicesEXT"); if(q){int nd=-1; q(0,NULL,&nd);} }
  dpy=pGet(NULL); int maj=-1,min=-1; int ok=pInit(dpy,&maj,&min); printf("init=%d ver=%d.%d\n",ok,maj,min);
  bindapi_t pBind=(bindapi_t)dlsym(h,"eglBindAPI"); getcfg_t pCfg=(getcfg_t)dlsym(h,"eglChooseConfig"); cctx_t pCtx=(cctx_t)dlsym(h,"eglCreateContext"); mkcur_t pMk=(mkcur_t)dlsym(h,"eglMakeCurrent");
  if(pBind&&pCfg&&pCtx&&pMk){ pBind(0x30A0); int ca[]={0x3033,0x0001,0x3040,0x0040,0x3038,0}; EGLConfig cfg=NULL; int nc=0; if(pCfg(dpy,ca,&cfg,1,&nc)&&nc){ int xa[]={0x3098,3,0x3038,0}; EGLContext ctx=pCtx(dpy,cfg,NULL,xa); if(ctx&&pMk(dpy,NULL,NULL,ctx)){ void *gl=dlopen("/system/lib64/libGLESv2.so",RTLD_NOW|RTLD_GLOBAL); typedef const char* (*gs_t)(unsigned); gs_t gp=(gs_t)dlsym(gl?gl:RTLD_DEFAULT,"glGetString"); if(gp) printf("GL_RENDERER=%s\n",gp(0x1F01)); } } }
  testone("base1080",1080,1920,0x300);
  testone("w1088",1088,1920,0x300);
  testone("w1024",1024,1920,0x300);
  testone("w1280",1280,720,0x300);
  testone("w1080+cpu",1080,1920,0x300|1|2);
  testone("w1088+cpu",1088,1920,0x300|1|2);
  testone("w1024x768",1024,768,0x300);
  testone("w512",512,512,0x300);
  testone("w1080_ubwc?",1080,1920,0x300|(1ULL<<63));
  testone("uB00",1080,1920,0x300|0x800);
  testone("uB33",1080,1920,0x300|0x800|0x3|0x30);
  testone("u333",1080,1920,0x300|0x3|0x30);
  testone("uData",1080,1920,0x300|(1ULL<<24));
  testone("uCube",1080,1920,0x300|(1ULL<<25));
  testone("w314",314,99,0x300);
  testone("w314_s",314,99,0x100);
  testone("w314_f",314,99,0x200);
  testone("w314_cpu",314,99,0x300|0x3|0x30);
  testone("w313",313,99,0x300);
  testone("w315",315,99,0x300);
  testone("w320",320,99,0x300);
  testone("w100",100,100,0x300);
  testone("w320x100",320,100,0x300);
  testone("w320x99",320,99,0x300);
  testone("w100x99",100,99,0x300);
  testone("w512x99",512,99,0x300);
  testone("w128x99",128,99,0x300);
  testone("w320x98",320,98,0x300);
  return 0;
}