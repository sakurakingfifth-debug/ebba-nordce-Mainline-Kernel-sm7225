#include <linux/input.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
int main(void){
  int fd=open("/dev/input/event0",O_WRONLY|O_NONBLOCK);
  if(fd<0){perror("open");return 1;}
  struct input_event ev[2];
  ev[0].type=EV_KEY; ev[0].code=KEY_VOLUMEDOWN; ev[0].value=0;
  ev[1].type=EV_SYN; ev[1].code=SYN_REPORT; ev[1].value=0;
  ssize_t n=write(fd,ev,sizeof(ev));
  if(n!=(ssize_t)sizeof(ev)){perror("write");return 2;}
  close(fd); return 0;
}