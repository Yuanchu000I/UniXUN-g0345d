/* G0345D L020 framebuffer console diagnostic, RAM-only. */
#define _GNU_SOURCE
#include <errno.h>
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
    if(n<=0) { dprintf(1,"L020 %s unavailable\n",label); return; }
    data[n]=0;
    for(ssize_t i=0;i<n;i++)
        if(data[i]<' ' || data[i]>'~') data[i]=' ';
    dprintf(1,"L020 %s %s\n",label,data);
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
                dprintf(1,"L020 %s",line);
        fclose(f);
    }
}

#include <dirent.h>
#include <limits.h>

static void enumerate(const char *label,const char *path,const char *prefix)
{
    DIR *dir=opendir(path);
    if(!dir) { dprintf(1,"L020 %s unavailable errno=%d\n",label,errno); return; }
    unsigned count=0;
    struct dirent *e;
    while((e=readdir(dir))) {
        if(e->d_name[0]=='.'||strncmp(e->d_name,prefix,strlen(prefix))) continue;
        if(count++<6) dprintf(1,"L020 %s %.60s\n",label,e->d_name);
    }
    closedir(dir);
    dprintf(1,"L020 %s count=%u\n",label,count);
}

static void bound(const char *bus,const char *name)
{
    char path[PATH_MAX];
    snprintf(path,sizeof path,"/sys/bus/%s/drivers/%s",bus,name);
    DIR *dir=opendir(path);
    if(!dir) { dprintf(1,"L020 %s missing errno=%d\n",name,errno); return; }
    unsigned count=0;
    struct dirent *e;
    while((e=readdir(dir))) {
        if(e->d_name[0]=='.'||!strcmp(e->d_name,"module")) continue;
        char target[256];
        if(readlinkat(dirfd(dir),e->d_name,target,sizeof target)<0) continue;
        if(count++<3) dprintf(1,"L020 %s -> %.65s\n",name,e->d_name);
    }
    closedir(dir);
    dprintf(1,"L020 %s bound=%u\n",name,count);
}

static void inventory(void)
{
    dprintf(1,"L020 INVENTORY BEGIN\n");
    bound("platform","qcom_apcs_ipc");
    bound("platform","qcom-rpm-proc");
    bound("platform","qcom_glink_rpm");
    bound("rpmsg","qcom_smd_rpm");
    bound("platform","qcom-clk-smd-rpm");
    bound("platform","gcc-msm8996");
    bound("platform","qcom_rpm_smd_regulator");
    enumerate("RPMSG","/sys/bus/rpmsg/devices","");
    enumerate("REG","/sys/class/regulator","regulator.");
    show("FB","/sys/class/graphics/fb0/name");
    show("ONLINE","/sys/devices/system/cpu/online");
    dprintf(1,"L020 INVENTORY END\n");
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

static void heartbeat(void)
{
    struct timespec when;
    if(clock_gettime(CLOCK_MONOTONIC,&when)) _exit(1);
    show("PREV_BOOT_REASON","/sys/firmware/devicetree/base/chosen/bootreason");
    show("WDT_BOOTSTATUS","/sys/class/watchdog/watchdog0/bootstatus");
    dprintf(1,"L020 STAT CPU=user+nice+system/idle ticks/sec=%ld\n",sysconf(_SC_CLK_TCK));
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
        dprintf(1,"L020 HEARTBEAT +%us uptime %lds cpu %d ",sec,(long)now.tv_sec,sched_getcpu());
        stats();
        if(sec==30) inventory();
        if(sec%30==0) show("ONLINE","/sys/devices/system/cpu/online");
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
                         "PS1=L020 \\w # ", "HISTFILE=/dev/null", NULL};
    execve(argv[0], argv, env);
error:
    perror("L020 shell");
    _exit(127);
}

int main(void)
{
    if (getpid() != 1)
        return 1;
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
    dprintf(1, "\nG0345D L020 /init PID %d\nLinux %s %s\nDebian %s arm64\n",
            getpid(), u.release, u.machine, release);

    snapshot();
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
            if (done == ticker) dprintf(1,"L020 HEARTBEAT EXITED\n");
            if (done == child)
                break;
        }
        dprintf(1, "L020 restarting tty1 shell\n");
        sleep(2);
    }
}
