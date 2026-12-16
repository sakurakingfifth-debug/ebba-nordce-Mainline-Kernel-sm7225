#include <stdio.h>
#include <stdint.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
typedef struct { char **nodes; int available_nodes; int bustype; } drmDevice;
int main(){
  setvbuf(stdout,NULL,_IONBF,0);
  void *h=dlopen("libdrm.so",RTLD_NOW|RTLD_GLOBAL);
  printf("libdrm=%p\n",h);
  if(!h){ printf("dlerr=%s\n",dlerror()); return 1; }
  typedef int (*getdevs_t)(unsigned, void**, int);
  getdevs_t pGet=(getdevs_t)dlsym(h,"drmGetDevices2");
  printf("drmGetDevices2=%p\n",(void*)pGet);
  if(!pGet) return 2;
  void *devs[64]; memset(devs,0,sizeof(devs));
  int n=pGet(0,devs,64);
  printf("drmGetDevices2 rc=%d\n",n);
  for(int i=0;i<n && i<64;i++){
    drmDevice *d=(drmDevice*)devs[i];
    printf(" dev%d ptr=%p avail=0x%x bustype=%d nodes=%p\n",i,(void*)d,d?d->available_nodes:-1,d?d->bustype:-1,d?(void*)d->nodes:0);
    if(d && d->nodes){
      for(int k=0;k<4;k++){ if(d->nodes[k]) { printf("   node%d=%s\n",k,d->nodes[k]); } }
    }
  }
  return 0;
}