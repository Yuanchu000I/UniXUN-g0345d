/* G0345D L101. Only initramfs PID 1 may complete an orderly device power request. */
#define _GNU_SOURCE
#include <errno.h>
#include <sys/syscall.h>
#include <linux/reboot.h>
#include <string.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

static void halt_init(const char *what)
{
    perror(what);
    for (;;)
        pause();
}

static void mount_virtual(const char *type, const char *path, unsigned long flags)
{
    if (mount(type, path, type, flags, NULL) < 0 && errno != EBUSY)
        halt_init(path);
}

static void attach_console(void)
{
    int fd = open("/dev/console", O_RDWR | O_NOCTTY);
    if (fd < 0)
        halt_init("open console");
    for (int i = 0; i <= 2; ++i)
        if (dup2(fd, i) < 0)
            halt_init("dup2 console");
    if (fd > 2)
        close(fd);
}

#include <time.h>
#include <string.h>
#include <sched.h>

static void show(const char *label, const char *path)
{
    char data[100];
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    ssize_t n=fd<0 ? -1 : read(fd,data,sizeof data-1);
    if(fd>=0) close(fd);
    if(n<=0) { dprintf(1,"L028 %s unavailable\n",label); return; }
    data[n]=0;
    for(ssize_t i=0;i<n;i++)
        if(data[i]<' ' || data[i]>'~') data[i]=' ';
    dprintf(1,"L028 %s %s\n",label,data);
}

static void snapshot(void)
{
    show("MODEL","/sys/firmware/devicetree/base/model");
    show("COMPAT","/sys/firmware/devicetree/base/compatible");
    show("PSCI","/sys/firmware/devicetree/base/psci/method");
    show("POSSIBLE","/sys/devices/system/cpu/possible");
    show("PRESENT","/sys/devices/system/cpu/present");
    show("ONLINE","/sys/devices/system/cpu/online");
    show("CLOCK","/sys/devices/system/clocksource/clocksource0/current_clocksource");
    show("FB","/sys/class/graphics/fb0/name");
    show("SIZE","/sys/class/graphics/fb0/virtual_size");
    show("INPUT","/proc/bus/input/devices");
    FILE *f=fopen("/proc/meminfo","r");
    char line[160];
    if(f) {
        while(fgets(line,sizeof line,f))
            if(!strncmp(line,"MemTotal:",9)||!strncmp(line,"MemAvailable:",13))
                dprintf(1,"L028 %s",line);
        fclose(f);
    }
}

#include <dirent.h>
#include <limits.h>

static void enumerate(const char *label,const char *path,const char *prefix)
{
    DIR *dir=opendir(path);
    if(!dir) { dprintf(1,"L028 %s unavailable errno=%d\n",label,errno); return; }
    unsigned count=0;
    struct dirent *e;
    while((e=readdir(dir))) {
        if(e->d_name[0]=='.'||strncmp(e->d_name,prefix,strlen(prefix))) continue;
        if(count++<6) dprintf(1,"L028 %s %.60s\n",label,e->d_name);
    }
    closedir(dir);
    dprintf(1,"L028 %s count=%u\n",label,count);
}

static void bound(const char *bus,const char *name)
{
    char path[PATH_MAX];
    snprintf(path,sizeof path,"/sys/bus/%s/drivers/%s",bus,name);
    DIR *dir=opendir(path);
    if(!dir) { dprintf(1,"L028 %s missing errno=%d\n",name,errno); return; }
    unsigned count=0;
    struct dirent *e;
    while((e=readdir(dir))) {
        if(e->d_name[0]=='.'||!strcmp(e->d_name,"module")) continue;
        char target[256];
        if(readlinkat(dirfd(dir),e->d_name,target,sizeof target)<0) continue;
        if(count++<3) dprintf(1,"L028 %s -> %.65s\n",name,e->d_name);
    }
    closedir(dir);
    dprintf(1,"L028 %s bound=%u\n",name,count);
}

static void rails(void)
{
    const char *base="/sys/class/regulator";
    DIR *dir=opendir(base);
    unsigned mask=0;
    if(!dir) { dprintf(1,"L028 RAILS unavailable\n"); return; }
    struct dirent *e;
    while((e=readdir(dir))) {
        if(strncmp(e->d_name,"regulator.",10)) continue;
        char path[PATH_MAX],name[96];
        snprintf(path,sizeof path,"%s/%s/name",base,e->d_name);
        FILE *f=fopen(path,"r");
        if(!f) continue;
        if(fgets(name,sizeof name,f)) {
            name[strcspn(name,"\r\n")]=0;
            if(!strcmp(name,"g0345d-l12")) mask|=1;
            if(!strcmp(name,"g0345d-l24")) mask|=2;
            dprintf(1,"L028 RAIL %.24s %.48s\n",e->d_name,name);
        }
        fclose(f);
    }
    closedir(dir);
    dprintf(1,"L028 REGISTERED L12=%u L24=%u\n",mask&1,mask>>1);
}

static void inventory(void)
{
    dprintf(1,"L028 INVENTORY BEGIN\n");
    bound("platform","qcom_apcs_ipc");
    bound("platform","qcom-apcs-msm8996-clk");
    bound("platform","qcom-msm8996-apcc");
    bound("platform","qcom-msm8996-cbf");
    bound("platform","qcom-rpm-proc");
    bound("platform","qcom_glink_rpm");
    bound("rpmsg","qcom_smd_rpm");
    bound("platform","qcom-clk-smd-rpm");
    bound("platform","gcc-msm8996");
    bound("platform","qcom_rpm_smd_regulator");
    enumerate("RPMSG","/sys/bus/rpmsg/devices","");
    enumerate("REG","/sys/class/regulator","regulator.");
    rails();
    bound("platform","qcom,qfprom");
    bound("platform","qcom-qusb2-phy");
    enumerate("PHY","/sys/class/phy","");
    show("BOOT","/sys/bus/platform/devices/7411000.phy/g0345d_boot");
    show("USB_PARENT","/sys/firmware/devicetree/base/soc@0/usb@6af8800/status");
    show("INIT","/sys/bus/platform/devices/7411000.phy/g0345d_init");
    bound("platform","dwc3-qcom-legacy");
    bound("platform","dwc3");
    enumerate("UDC","/sys/class/udc","");
    show("STATE","/sys/class/udc/6a00000.usb/state");
    show("SPEED","/sys/class/udc/6a00000.usb/current_speed");
    show("TTYGS0","/sys/class/tty/ttyGS0/dev");
    show("MAX_SPEED","/sys/class/udc/6a00000.usb/maximum_speed");
    show("FB","/sys/class/graphics/fb0/name");
    show("ONLINE","/sys/devices/system/cpu/online");
    dprintf(1,"L028 INVENTORY END\n");
}

/* Cumulative user+nice+system and idle in /proc/stat clock ticks. */
static void stats(void)
{
    FILE *f=fopen("/proc/stat","r");
    if(!f) { dprintf(1," STAT unavailable\n"); return; }
    char line[512];
    unsigned id;
    unsigned long long u,n,k,idle;
    while(fgets(line,sizeof line,f)) {
        if(strncmp(line,"cpu",3)) break;
        if(line[3]>='0' && line[3]<='3' &&
           sscanf(line,"cpu%u %llu %llu %llu %llu",&id,&u,&n,&k,&idle)==5)
            dprintf(1," C%u=%llu/%llu",id,u+n+k,idle);
    }
    fclose(f);
    dprintf(1,"\n");
}

#include <sys/klog.h>
#include <sys/stat.h>

static void dump_file(const char *path, int tree)
{
    printf("\n[%s]\n",path);
    FILE *fp=fopen(path,"r");
    if(!fp){printf("unavailable errno=%d\n",errno);return;}
    int c;
    while((c=fgetc(fp))!=EOF){
        if(tree==2) printf("%02x",(unsigned)c);
        else putchar(c==0?'\n':c);
    }
    if(ferror(fp)) printf("read error errno=%d",errno);
    fclose(fp);
    putchar('\n');
}

static int report(const char *mode)
{
    int all=!strcmp(mode,"all");
    if(all || !strcmp(mode,"sys")){
        struct utsname u;
        if(!uname(&u)) printf("L028 %s %s %s\n",u.sysname,u.release,u.machine);
        dump_file("/proc/uptime",0);
        dump_file("/proc/meminfo",0);
        dump_file("/proc/stat",0);
    }
    if(all || !strcmp(mode,"dt")){
        dump_file("/sys/firmware/devicetree/base/model",1);
        dump_file("/sys/firmware/devicetree/base/compatible",1);
        dump_file("/sys/firmware/devicetree/base/soc@0/usb@6af8800/status",1);
        dump_file("/sys/firmware/devicetree/base/soc@0/usb@6af8800/usb@6a00000/dr_mode",1);
        dump_file("/sys/firmware/devicetree/base/soc@0/phy@7411000/reg",2);
    }
    if(all || !strcmp(mode,"drivers")){
        fflush(stdout);
        inventory();
        DIR *dir=opendir("/sys/bus/platform/devices");
        if(dir){
            struct dirent *e;
            while((e=readdir(dir))){
                if(e->d_name[0]=='.') continue;
                char path[300],buf[512];
                snprintf(path,sizeof path,"%s/driver",e->d_name);
                ssize_t len=readlinkat(dirfd(dir),path,buf,sizeof(buf)-1);
                if(len>0){
                    buf[len]=0;
                    char *base=strrchr(buf,'/');
                    printf("%s -> %s\n",e->d_name,base?base+1:buf);
                }
            }
            closedir(dir);
        } else printf("platform unavailable errno=%d\n",errno);
    }
    if(all || !strcmp(mode,"irq")){
        dump_file("/proc/interrupts",0);
        dump_file("/proc/softirqs",0);
    }
    if(all || !strcmp(mode,"log")){
        static char logbuf[262144];
        int n=klogctl(3,logbuf,sizeof logbuf);
        if(n<0){printf("klog unavailable errno=%d\n",errno);return 1;}
        printf("\n[klog latest %d bytes]\n",n);
        fwrite(logbuf,1,n,stdout);
    }
    return fflush(stdout) || ferror(stdout);
}

static void collect(unsigned sec)
{
    char name[64];
    snprintf(name,sizeof name,"/run/l028-%u.txt",sec);
    pid_t p=fork();
    if(!p){
        int fd=open(name,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
        if(fd<0 || dup2(fd,1)<0) _exit(2);
        close(fd);
        _exit(report("all"));
    }
    int st=0;
    if(p<0 || waitpid(p,&st,0)!=p || st)
        dprintf(1,"L028 DIAG ERROR %s\n",name);
    else dprintf(1,"L028 DIAG OK %s\n",name);
}

static int diag_cli(int argc,char **argv)
{
    const char *mode=argc==2?argv[1]:"";
    const char *names[]={"all","sys","dt","drivers","irq","log",NULL};
    for(int i=0;names[i];i++) if(!strcmp(mode,names[i])) return report(mode);
    fprintf(stderr,"gdiag {all|sys|dt|drivers|irq|log}\n");
    return 2;
}

static void heartbeat(void)
{
    struct timespec when;
    if(clock_gettime(CLOCK_MONOTONIC,&when)) _exit(1);
    show("PREV_BOOT_REASON","/sys/firmware/devicetree/base/chosen/bootreason");
    show("WDT_BOOTSTATUS","/sys/class/watchdog/watchdog0/bootstatus");
    dprintf(1,"L028 STAT CPU=user+nice+system/idle ticks/sec=%ld\n",sysconf(_SC_CLK_TCK));
    show("PANIC","/proc/sys/kernel/panic");
    show("OOPS","/proc/sys/kernel/panic_on_oops");
    inventory();
    for(unsigned sec=5; ; sec+=5) {
        struct timespec next=when;
        next.tv_sec+=sec;
        int err;
        do { err=clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&next,NULL); } while(err==EINTR);
        if(err) _exit(1);
        struct timespec now;
        if(clock_gettime(CLOCK_MONOTONIC,&now)) _exit(1);
        dprintf(1,"L028 HEARTBEAT +%us uptime %lds cpu %d ",sec,(long)now.tv_sec,sched_getcpu());
        stats();
        if(sec%15==0 && !access("/dev/ttyGS0",F_OK))
            show("STATE","/sys/class/udc/6a00000.usb/state");
        if(sec==30) inventory();
        if(sec==5 || sec==30 || sec==85) collect(sec);
        if(sec%30==0) show("ONLINE","/sys/devices/system/cpu/online");
    }
}

#include <termios.h>

#include <poll.h>
#include <signal.h>

static void usb_bash(int fd)
{
    struct termios t;
    if (setsid()<0 || ioctl(fd,TIOCSCTTY,0)<0 || tcgetattr(fd,&t)) _exit(124);
    t.c_iflag = ICRNL | IXON;
    t.c_oflag = OPOST | ONLCR;
    t.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN;
    t.c_cflag &= ~CLOCAL;
    t.c_cflag |= HUPCL;
    t.c_cc[VINTR]=3; t.c_cc[VEOF]=4; t.c_cc[VERASE]=127;
    if (tcsetattr(fd,TCSAFLUSH,&t)) _exit(125);
    for(int i=0;i<3;++i) if(dup2(fd,i)<0) _exit(126);
    if(fd>2) close(fd);
    char *const args[]={"/bin/bash","--noprofile","--norc","-i",NULL};
    char *const env[]={"HOME=/root","TERM=vt100","PATH=/usr/sbin:/usr/bin:/sbin:/bin",
                       "HISTFILE=/dev/null","PS1=L028 USB \\w # ","TMOUT=300",NULL};
    execve(args[0],args,env);
    _exit(127);
}

/* One read-only sample per request. An independent reader leaves klog intact. */
static void live_sample(int fd, int *logfd, unsigned seq)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC,&now);
    dprintf(fd,"L028 BEGIN %u %ld.%03ld\n",seq,(long)now.tv_sec,now.tv_nsec/1000000);
    const char *paths[]={"/sys/devices/system/cpu/online","/proc/interrupts"};
    for(unsigned i=0;i<2;i++){
        FILE *f=fopen(paths[i],"r");
        if(!f){dprintf(fd,"ERR %s %d\n",paths[i],errno);continue;}
        char row[512];
        while(fgets(row,sizeof row,f))
            if(!i || strstr(row,"arch_timer") || strstr(row,"glink-rpm") ||
               strstr(row,"dwc3") || strstr(row,"IPI") || strstr(row,"Err:"))
                dprintf(fd,"%s %s",i?"IRQ":"ONLINE",row);
        fclose(f);
    }
    if(*logfd<0) *logfd=open("/dev/kmsg",O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    if(*logfd<0) dprintf(fd,"ERR kmsg open %d\n",errno);
    else for(int i=0;i<512;i++){
        static char record[16384];
        ssize_t n=read(*logfd,record,sizeof(record)-1);
        if(n<=0){
            if(n<0 && errno==EPIPE){dprintf(fd,"ERR kmsg overrun\n");continue;}
            if(n<0 && errno!=EAGAIN) dprintf(fd,"ERR kmsg read %d\n",errno);
            break;
        }
        record[n]=0;
        dprintf(fd,"K %s",record);
    }
    dprintf(fd,"L028 END %u\n",seq);
}

static void bundle(int fd)
{
    const char *path="/run/p2/payload";
    if(!access("/run/p2/from-cache",F_OK) && !access("/run/p2/ready",F_OK)){
        dprintf(fd,"P2 cached\n");return;
    }
    if(access("/run/p2/ready",F_OK)==0 || access("/run/p2/accept",F_OK)!=0) {
        dprintf(fd,"P2 busy\n");return;
    }
    int out=open(path,O_WRONLY|O_TRUNC|O_CLOEXEC|O_NOFOLLOW);
    if(out<0){dprintf(fd,"P2 closed\n");return;}
    size_t left=64317440;
    dprintf(fd,"P2 ready %zu\n",left);
    while(left){
        unsigned char buf[16384];
        struct pollfd p={.fd=fd,.events=POLLIN};
        if(poll(&p,1,6000)!=1 || !(p.revents&POLLIN))break;
        ssize_t n=read(fd,buf,left<sizeof buf?left:sizeof buf);
        if(n<=0 || write(out,buf,n)!=n)break;
        left-=n;
    }
    close(out);
    if(!left && rename("/run/p2/accept","/run/p2/ready")==0)
        dprintf(fd,"P2 complete\n");
    else dprintf(fd,"P2 incomplete\n");
}

static void acm_probe(void)
{
    for (;;) {
        int fd=open("/dev/ttyGS0",O_RDWR|O_NOCTTY|O_NONBLOCK);
        if(fd<0){sleep(1);continue;}
        struct termios t;
        if(tcgetattr(fd,&t)) goto retry;
        cfmakeraw(&t);
        t.c_cflag |= CLOCAL|CREAD;
        if(tcsetattr(fd,TCSAFLUSH,&t)||fcntl(fd,F_SETFL,0)) goto retry;
        char line[32], c;
        int logfd=-1;
        unsigned seq=0;
        unsigned n=0;
        for (;;) {
            struct pollfd p={.fd=fd,.events=POLLIN};
            int rc=poll(&p,1,1000);
            if(rc<0 || (p.revents&(POLLERR|POLLHUP|POLLNVAL))) break;
            if(!rc) continue;
            if(read(fd,&c,1)!=1) break;
            if(c!='\r' && c!='\n'){
                if(n<sizeof(line)) line[n++]=c;
                continue;
            }
            if(!n) continue;
            if(n==8 && !memcmp(line,"BUNDLE99",8)) bundle(fd);
            else if(n==4 && !memcmp(line,"PING",4)) dprintf(fd,"L028 PONG\r\n");
            else if(n==6 && !memcmp(line,"STATUS",6)){
                struct utsname u;
                if(!uname(&u)) dprintf(fd,"L028 %s %s %s\r\n",u.sysname,u.release,u.machine);
            } else if((n==5 && !memcmp(line,"STAGE",5)) || (n==3 && !memcmp(line,"GPU",3)) || (n==6 && !memcmp(line,"HEALTH",6)) || (n==4 && !memcmp(line,"DIAG",4))){
                char buf[100]={0};int f=open(n==4?"/run/diag":n==6?"/run/health":n==3?"/run/gpu":"/run/stage",O_RDONLY);
                if(f>=0){if(read(f,buf,99)<0)buf[0]=0;close(f);}
                dprintf(fd,"L082 %s\r\n",buf);
            } else if(n==4 && !memcmp(line,"WAKE",4)){
                char b[150]={0};int f=open("/run/wake",O_RDONLY);
                if(f>=0){if(read(f,b,sizeof(b)-1)<0)b[0]=0;close(f);}
                dprintf(fd,"L094 %s\r\n",b);
            } else if(n==6 && !memcmp(line,"CHARGE",6)){
                int f=open("/run/charge.tsv",O_RDONLY|O_NOFOLLOW);
                dprintf(fd,"L089 BEGIN\n");
                if(f>=0){
                    off_t size=lseek(f,0,SEEK_END);
                    off_t start=size>65536?size-65536:0;
                    if(lseek(f,start,SEEK_SET)==start){
                        char chunk[1024];
                        for(off_t left=size-start;left>0;){
                            ssize_t nr=read(f,chunk,left>1024?1024:left);
                            if(nr<=0)break;
                            if(write(fd,chunk,nr)!=nr)break;
                            left-=nr;
                        }
                    }
                    close(f);
                }
                dprintf(fd,"\nL089 END\n");
            } else if(n==4 && !memcmp(line,"VIBE",4)){
                int f=open("/sys/class/leds/g0345d:vibrator/brightness",O_WRONLY);
                if(f>=0){if(write(f,"300\n",4)<0){} close(f);}
                else { dprintf(fd,"L114 VIBE open_err=%d\r\n",errno); }
                usleep(50000);
                char db[1024]={0};
                int df=open("/sys/class/leds/g0345d:vibrator/hap_dbg",O_RDONLY);
                if(df>=0){ssize_t nr=read(df,db,sizeof(db)-1);if(nr>0)db[nr]=0;close(df);}
                dprintf(fd,"L116 VIBE OK\r\n%s\r\n",db);
            } else if(n==5 && !memcmp(line,"TORCH",5)){
                int f=open("/sys/class/leds/g0345d:torch/brightness",O_WRONLY);
                if(f>=0){if(write(f,"4\n",2)<0){} close(f); sleep(2); char tb[256]={0}; int tf=open("/sys/class/leds/g0345d:torch/torch_dbg",O_RDONLY); if(tf>=0){ssize_t nr=read(tf,tb,sizeof(tb)-1);if(nr>0)tb[nr]=0;close(tf);} f=open("/sys/class/leds/g0345d:torch/brightness",O_WRONLY); if(f>=0){if(write(f,"0\n",2)<0){} close(f);} dprintf(fd,"L120 TORCH OK\r\n%s\r\n",tb);}
                else { dprintf(fd,"L114 TORCH open_err=%d\r\n",errno); }
            } else if(n==8 && !memcmp(line,"FASTBOOT",8)){
                int rf=open("/run/rescue",O_CREAT|O_WRONLY,0600);
                if(rf>=0)close(rf);
                dprintf(fd,"L117 syncing and entering fastboot\r\n");
                for(int k=0;k<15;k++){
                    char sb[32]={0}; int sf=open("/run/stage",O_RDONLY);
                    if(sf>=0){if(read(sf,sb,31)<0)sb[0]=0;close(sf);}
                    if(strstr(sb,"rescued")||strstr(sb,"unmounted"))break;
                    sleep(1);
                }
                sync();
                syscall(SYS_reboot,LINUX_REBOOT_MAGIC1,LINUX_REBOOT_MAGIC2,LINUX_REBOOT_CMD_RESTART2,"bootloader");
            } else if(n==6 && !memcmp(line,"RESCUE",6)){
                int f=open("/run/rescue",O_CREAT|O_WRONLY,0600);
                if(f>=0)close(f);
                dprintf(fd,"L082 rescue requested\r\n");
            } else {
                dprintf(fd,"L082 RESCUE read-only USB\r\n");
                sleep(1);
            }
            n=0;
        }
        if(logfd>=0) close(logfd);
retry:
        if(fd>=0) close(fd);
        sleep(1);
    }
}

static void shell(void)
{
    if (setsid() == -1)
        goto error;
    int tty = open("/dev/tty1", O_RDWR | O_NOCTTY);
    if (tty < 0 || ioctl(tty, TIOCSCTTY, 0) < 0)
        goto error;
    for (int i = 0; i <= 2; ++i)
        if (dup2(tty, i) < 0)
            goto error;
    close(tty);
    if (tcgetpgrp(0) != getpgrp()) {
        errno = ENOTTY;
        goto error;
    }
    char *const argv[] = {"/bin/bash", "--noprofile", "--norc", "-i", NULL};
    char *const env[] = {"HOME=/root", "TERM=linux", "PATH=/usr/sbin:/usr/bin:/sbin:/bin",
                         "PS1=L028 \\w # ", "HISTFILE=/dev/null", NULL};
    execve(argv[0], argv, env);
error:
    perror("L028 shell");
    _exit(127);
}

int main(int argc,char **argv)
{
    if (getpid() != 1)
        return diag_cli(argc,argv);
    mount_virtual("devtmpfs", "/dev", MS_NOSUID);
    attach_console();
    mount_virtual("proc", "/proc", MS_NOSUID | MS_NODEV | MS_NOEXEC);
    mount_virtual("sysfs", "/sys", MS_NOSUID | MS_NODEV | MS_NOEXEC);

    struct utsname u;
    char release[48];
    if (uname(&u) < 0)
        halt_init("uname");
    FILE *in = fopen("/etc/debian_version", "r");
    if (!in || fscanf(in, "%47s", release) != 1)
        halt_init("Debian version");
    fclose(in);
    dprintf(1, "\nG0345D L028 /init PID %d\nLinux %s %s\nDebian %s arm64\n",
            getpid(), u.release, u.machine, release);

    if(symlink("/init","/usr/bin/gdiag")) perror("gdiag");
    if(!access("/sys/firmware/devicetree/base/model",F_OK)){
        char model[128]={0};
        int f=open("/sys/firmware/devicetree/base/model",O_RDONLY);
        if(f>=0){if(read(f,model,sizeof model-1)<0)model[0]=0;close(f);}
        if(!strcmp(model,"Gree G0345D")){
            if(!fork())acm_probe();
            sleep(12);
            pid_t ui=fork();
            if(!ui){execl("/bin/bash","bash","/auto.sh",NULL);_exit(127);}
            int status=-1;
            pid_t reaped=-1;
            if(ui>0)do{reaped=waitpid(ui,&status,0);}while(reaped<0&&errno==EINTR);
            sync();
            /* Only specific, clean supervisor exit codes can select machine
             * shutdown. A stale request in the chroot is never sufficient. */
            if(ui>0 && reaped==ui && WIFEXITED(status) &&
               (WEXITSTATUS(status)==101||WEXITSTATUS(status)==102) &&
               access("/run/g3-clean",F_OK)==0 && access("/run/rescue",F_OK)!=0 &&
               access("/sys/fs/ext4/sda9",F_OK)<0 && errno==ENOENT){
                int f=open("/sys/class/block/sda/ro",O_RDONLY|O_CLOEXEC);
                char ro[3]={0};
                if(f>=0 && read(f,ro,2)==2 && !memcmp(ro,"1\n",2)){
                    close(f);
                    int cmd=WEXITSTATUS(status)==101?LINUX_REBOOT_CMD_RESTART:LINUX_REBOOT_CMD_POWER_OFF;
                    int st=open("/run/stage",O_WRONLY|O_TRUNC|O_CLOEXEC);
                    if(st>=0){dprintf(st,"clean-%s",WEXITSTATUS(status)==101?"reboot":"poweroff");close(st);}
                    sleep(2);
                    sync();
                    if(access("/run/rescue",F_OK)!=0)
                        syscall(SYS_reboot,LINUX_REBOOT_MAGIC1,LINUX_REBOOT_MAGIC2,cmd,NULL);
                }else if(f>=0)close(f);
            }
            for(int tries=0;tries<3;tries++){
                pid_t p=fork();
                if(!p){
                    int bl=open("/sys/class/backlight/g0345d-dcs/brightness",O_WRONLY);
                    if(bl<0 || write(bl,"64\n",3)!=3)_exit(20);
                    close(bl);
                    sleep(1);
                    execl("/panel","panel",NULL);_exit(127);}
                int status;
                if(p>0 && waitpid(p,&status,0)==p && status==0)break;
                sleep(5);
            }
            sync();
            syscall(SYS_reboot,LINUX_REBOOT_MAGIC1,LINUX_REBOOT_MAGIC2,LINUX_REBOOT_CMD_RESTART2,"bootloader");
            for(;;)pause();
        }
    }
    if(!access("/sys/firmware/devicetree/base/soc@0",F_OK))for(;;)pause();
    snapshot();
    pid_t acm=fork();
    if(acm==0) acm_probe();
    if(acm<0) perror("ACM fork");
    pid_t ticker=fork();
    if(ticker==0) heartbeat();
    if(ticker<0) perror("heartbeat fork");
    for (;;) {
        pid_t child = fork();
        if (child < 0)
            halt_init("fork");
        if (child == 0)
            shell();
        for (;;) {
            int status;
            pid_t done = waitpid(-1, &status, 0);
            if (done == -1 && errno == EINTR)
                continue;
            if (done == -1)
                halt_init("waitpid");
            if (done == ticker) dprintf(1,"L028 HEARTBEAT EXITED\n");
            if (done == child)
                break;
        }
        dprintf(1, "L028 restarting tty1 shell\n");
        sleep(2);
    }
}
