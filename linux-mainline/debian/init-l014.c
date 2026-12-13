/* G0345D L014 framebuffer console diagnostic, RAM-only. */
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
    if(n<=0) { dprintf(1,"L014 %s unavailable\n",label); return; }
    data[n]=0;
    for(ssize_t i=0;i<n;i++)
        if(data[i]<' ' || data[i]>'~') data[i]=' ';
    dprintf(1,"L014 %s %s\n",label,data);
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
                dprintf(1,"L014 %s",line);
        fclose(f);
    }
    cpu_set_t initial,one;
    if(sched_getaffinity(0,sizeof initial,&initial)==0) {
        unsigned mask=0;
        for(int i=0;i<2;i++) {
            // Probe both CPUs even when the inherited mask only includes CPU 0.
            CPU_ZERO(&one);
            CPU_SET(i,&one);
            if(!sched_setaffinity(0,sizeof one,&one) && sched_getcpu()==i)
                mask |= 1U<<i;
        }
        if(sched_setaffinity(0,sizeof initial,&initial)) halt_init("restore affinity");
        dprintf(1,"L014 EXEC MASK %02X\n",mask);
    } else perror("sched_getaffinity");
}

static int set_cpu1(int up)
{
    const char *op=up?"UP":"DOWN";
    const char *expected=up?"0\n":"0-1\n";
    char state[8]={0};
    int fd=open("/sys/devices/system/cpu/online",O_RDONLY);
    if(fd<0 || read(fd,state,sizeof state-1)!=(ssize_t)strlen(expected) || strcmp(state,expected)) {
        if(fd>=0) close(fd);
        dprintf(1,"L014 CPU1 %s SKIP unexpected online set\n",op);
        return 0;
    }
    close(fd);
    dprintf(1,"L014 CPU1 %s REQUEST\n",op);
    fd=open("/sys/devices/system/cpu/cpu1/online",O_WRONLY);
    if(fd<0) { perror("L014 CPU1 open"); return 0; }
    ssize_t n=write(fd,up?"1\n":"0\n",2);
    int err=errno;
    close(fd);
    if(n!=2) { dprintf(1,"L014 CPU1 %s ERROR n=%zd errno=%d\n",op,n,n<0?err:0); return 0; }
    dprintf(1,"L014 CPU1 %s RETURN OK\n",op);
    snapshot();
    return 1;
}

static void heartbeat(void)
{
    struct timespec when;
    if(clock_gettime(CLOCK_MONOTONIC,&when)) _exit(1);
    int raised=0;
    for(unsigned sec=5; ; sec+=5) {
        struct timespec next=when;
        next.tv_sec+=sec;
        int err;
        do { err=clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&next,NULL); } while(err==EINTR);
        if(err) _exit(1);
        struct timespec now;
        if(clock_gettime(CLOCK_MONOTONIC,&now)) _exit(1);
        dprintf(1,"\nL014 HEARTBEAT +%us uptime %lds cpu %d\n",sec,(long)now.tv_sec,sched_getcpu());
        if(sec==15) raised=set_cpu1(1);
        if(sec==25 && raised) set_cpu1(0);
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
                         "PS1=L014 \\w # ", "HISTFILE=/dev/null", NULL};
    execve(argv[0], argv, env);
error:
    perror("L014 shell");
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
    dprintf(1, "\nG0345D L014 /init PID %d\nLinux %s %s\nDebian %s arm64\n",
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
            if (done == ticker) dprintf(1,"L014 HEARTBEAT EXITED\n");
            if (done == child)
                break;
        }
        dprintf(1, "L014 restarting tty1 shell\n");
        sleep(2);
    }
}
