#include <linux/input.h>
#include <sys/ioctl.h>
#include <signal.h>
#include <poll.h>
#include <unistd.h>
#include <stdio.h>
#include <fcntl.h>
#include <string.h>
#include <time.h>
#define BL "/sys/class/backlight/g0345d-dcs/"
static volatile sig_atomic_t done;
static void stop(int s){done=1;}
static int get(void){int v=-1;FILE*f=fopen(BL "actual_brightness","r");if(f){if(fscanf(f,"%d",&v)!=1)v=-1;fclose(f);}return v;}
static int set(int v){int fd=open(BL "brightness",O_WRONLY);if(fd<0)return -1;int ok=dprintf(fd,"%d\n",v);close(fd);return ok>0&&get()==v?0:-1;}
static int up,minus,gree;
static void state(int n,int off){FILE*f=fopen("/run/key.state","w");if(f){fprintf(f,"k%d%s+%d-%dg%d",n,off?"off":"on",up,minus,gree);fclose(f);}}
static int device(const char *name){
 for(int i=0;i<16;i++){char path[64],buf[96]={0};snprintf(path,sizeof path,"/dev/input/event%d",i);int fd=open(path,O_RDONLY|O_NONBLOCK);
 if(fd<0)continue;
 if(ioctl(fd,EVIOCGNAME(sizeof buf),buf)>0&&!strcmp(name,buf))return fd;
 close(fd);}return -1;
}
#define PWR "/run/g3-power/"
static long mono(void){
 struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
 return t.tv_sec*1000+t.tv_nsec/1000000;
}
static int asleep(void){
 return !access(PWR "sleeping",F_OK);
}
static void menu(void){
 int f=open(PWR "menu",O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
 if(f>=0)close(f);
}
int main(void){
 int k=device("pm8941_pwrkey"),t=device("Synaptics NX608-JDIA"),off=0,n=0,v=64;
 if(k<0||t<0||ioctl(k,EVIOCGRAB,1))return 1;
 signal(SIGTERM,stop);signal(SIGINT,stop);
 struct pollfd p[4]={{k,POLLIN,0},{t,POLLIN,0},{device("pm8941_resin"),POLLIN,0},{device("gpio-keys"),POLLIN,0}};
 int clockid=CLOCK_MONOTONIC;
 if(ioctl(k,EVIOCSCLOCKID,&clockid)<0)return 2;
 long down=0;int held=0,guard=0;state(n,0);
 while(!done){
  if(poll(p,4,(down&&!held)?45:125)<0)continue;
  if(asleep()){
   down=0;held=0;
   if(!guard&&!off&&ioctl(t,EVIOCGRAB,1)==0)guard=1;
  }else{
   if(guard){ioctl(t,EVIOCGRAB,0);guard=0;}
   if(down&&!held&&!off&&mono()-down>=680&&!(p[0].revents&POLLIN)){
    menu();held=1;state(++n,off);
   }
  }
  if((p[0].revents|p[1].revents)&(POLLERR|POLLHUP|POLLNVAL))break;
  struct input_event e[32];int r;
  if(p[1].revents&POLLIN)while(read(t,e,sizeof e)>0){}
  for(int j=2;j<4;j++)if(p[j].revents&POLLIN){
   r=read(p[j].fd,e,sizeof e);
   for(int i=0;i<r/(int)sizeof(*e);i++){
    if(e[i].type!=EV_KEY||e[i].value!=1)continue;
    if(e[i].code==KEY_VOLUMEUP)up++;
    if(e[i].code==KEY_VOLUMEDOWN)minus++;
    if(e[i].code==KEY_MUTE)gree++;
    state(n,off);
   }
  }
  if(!(p[0].revents&POLLIN))continue;
  r=read(k,e,sizeof e);
  for(int i=0;i<r/(int)sizeof(*e);i++){
   if(e[i].type!=EV_KEY||e[i].code!=KEY_POWER)continue;
   long ms=e[i].time.tv_sec*1000+e[i].time.tv_usec/1000;
   if(asleep()){down=0;held=0;continue;}
   if(e[i].value==1){down=ms;held=0;continue;}
   if(e[i].value||!down)continue;
   long dt=ms-down;down=0;
   if(held){held=0;continue;}
   if(dt<20)continue;
   if(!off&&dt>=680){menu();state(++n,off);continue;}
   if(dt>5000)continue;
   if(off){if(set(v)&&set(64))continue;ioctl(t,EVIOCGRAB,0);off=0;}
   else{int level=get();
    if(level<=0){if(!set(v))state(++n,0);continue;}
    if(level<=234)v=level;
    if(ioctl(t,EVIOCGRAB,1))continue;
    if(set(0)){set(v);ioctl(t,EVIOCGRAB,0);continue;}off=1;
    int fd=open(PWR "cancel-menu",O_CREAT|O_WRONLY,0600);if(fd>=0)close(fd);
   }
   state(++n,off);
  }
 }
 if(off){set(v);ioctl(t,EVIOCGRAB,0);}
 close(k);close(t);return 0;
}
