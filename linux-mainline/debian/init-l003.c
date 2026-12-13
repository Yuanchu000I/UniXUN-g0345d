/* G0345D L003 framebuffer console diagnostic, RAM-only. */
#define _GNU_SOURCE
#include <errno.h>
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
                         "PS1=L003 \\w # ", "HISTFILE=/dev/null", NULL};
    execve(argv[0], argv, env);
error:
    perror("L003 shell");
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
    dprintf(1, "\nG0345D L003 /init PID %d\nLinux %s %s\nDebian %s arm64\n",
            getpid(), u.release, u.machine, release);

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
            if (done == child)
                break;
        }
        dprintf(1, "L003 restarting tty1 shell\n");
        sleep(2);
    }
}
