#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static void
ensure_dir(const char *path)
{
    if (mkdir(path, 0755) < 0 && errno != EEXIST) {
        dprintf(STDERR_FILENO, "mkdir %s failed: %d\n", path, errno);
    }
}

static void
mount_virtual(const char *source, const char *target, const char *type, unsigned long flags)
{
    if (mount(source, target, type, flags, NULL) < 0 && errno != EBUSY) {
        dprintf(STDERR_FILENO, "mount %s at %s failed: %d\n", type, target, errno);
    }
}

int
main(void)
{
    static const char *const bash_args[] = {
        "/bin/bash", "-c",
        "printf 'G0345D Debian arm64 minbase userspace\\n'; "
        "cat /etc/debian_version; "
        "while :; do /bin/bash -i; shell_status=$?; "
        "printf '\\nG0345D interactive shell exited (%s); PID 1 remains active\\n' \"$shell_status\"; "
        "sleep 1; done",
        NULL
    };
    const char *const bash_env[] = {
        "HOME=/root", "TERM=vt100", "PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", NULL
    };
    int console;

    if (getpid() != 1) {
        dprintf(STDERR_FILENO, "G0345D Debian init must run as PID 1\n");
        return 1;
    }

    ensure_dir("/dev");
    ensure_dir("/proc");
    ensure_dir("/sys");
    ensure_dir("/run");
    ensure_dir("/tmp");

    mount_virtual("devtmpfs", "/dev", "devtmpfs", MS_NOSUID);
    mount_virtual("proc", "/proc", "proc", MS_NOSUID | MS_NOEXEC | MS_NODEV);
    mount_virtual("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NOEXEC | MS_NODEV);

    console = open("/dev/console", O_RDWR | O_CLOEXEC);
    if (console >= 0) {
        dup2(console, STDIN_FILENO);
        dup2(console, STDOUT_FILENO);
        dup2(console, STDERR_FILENO);
        if (console > STDERR_FILENO) {
            close(console);
        }
    }

    dprintf(STDOUT_FILENO, "G0345D L002 Debian init entering userspace\n");
    execve(bash_args[0], (char *const *)bash_args, (char *const *)bash_env);
    dprintf(STDERR_FILENO, "exec /bin/bash failed: %d\n", errno);
    for (;;) {
        pause();
    }
}
