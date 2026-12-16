#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
  const char *path = (argc > 1) ? argv[1] : "/data/local/tmp/m32/libEGL_mesa.so";
  printf("dlopen(%s)\n", path);
  void *h = dlopen(path, RTLD_NOW);
  if (!h) { printf("DLOPEN_FAIL: %s\n", dlerror()); return 1; }
  printf("DLOPEN_OK\n");
  dlerror();
  void *fn = dlsym(h, "eglGetDisplay");
  const char *e = dlerror();
  printf("eglGetDisplay=%p err=%s\n", fn, e ? e : "(null)");
  if (!fn) return 2;
  typedef void* (*eglGetDisplay_t)(void*);
  void *dpy = ((eglGetDisplay_t)fn)((void*)0);
  printf("eglGetDisplay()=%p\n", dpy);
  dlerror();
  void *ini = dlsym(h, "eglInitialize");
  e = dlerror();
  printf("eglInitialize=%p err=%s\n", ini, e ? e : "(null)");
  if (!ini) return 3;
  typedef int (*eglInitialize_t)(void*, int*, int*);
  int maj=-1, min=-1;
  int r = ((eglInitialize_t)ini)(dpy, &maj, &min);
  printf("eglInitialize rc=%d ver=%d.%d\n", r, maj, min);
  return r ? 4 : 0;
}