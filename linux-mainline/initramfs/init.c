// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

static int console_fd = -1;
static int kmsg_fd = -1;
static const char identity[] = "G0345D-L001-initramfs-v1";

static void write_record(int fd, const char *line, size_t size)
{
    if (fd < 0)
        return;
    /* A blocked or unavailable sink must not stop the heartbeat. */
    ssize_t written = write(fd, line, size);
    if (written < 0 && errno == EINTR) {
        written = write(fd, line, size);
    }
    /* Short writes or EAGAIN may drop a record. The next heartbeat retries. */
    (void)written;
}

/* Bounded, best-effort records. O_NONBLOCK behavior still depends on the sink. */
static void log_line(const char *format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    int used = vsnprintf(line, sizeof(line) - 1, format, args);
    va_end(args);
    if (used < 0)
        return;
    size_t size = (size_t)used < sizeof(line) - 1 ? (size_t)used : sizeof(line) - 2;
    line[size++] = '\n';
    write_record(console_fd, line, size);
    write_record(kmsg_fd, line, size);
}

static void mount_virtual(const char *type, const char *path, unsigned long flags)
{
    if (mkdir(path, 0755) < 0 && errno != EEXIST) {
        log_line("%s mkdir %s failed: %s", identity, path, strerror(errno));
        return;
    }
    if (mount(type, path, type, flags, NULL) < 0)
        log_line("%s mount %s failed: %s", identity, path, strerror(errno));
    else
        log_line("%s mounted %s", identity, path);
}

static void print_file(const char *path)
{
    char line[384];
    FILE *stream = fopen(path, "re");
    if (!stream) {
        log_line("%s read %s failed: %s", identity, path, strerror(errno));
        return;
    }
    while (fgets(line, sizeof(line), stream)) {
        line[strcspn(line, "\n")] = '\0';
        log_line("%s %s: %s", identity, path, line);
    }
    if (ferror(stream))
        log_line("%s read %s incomplete", identity, path);
    fclose(stream);
}

int main(void)
{
    if (getpid() != 1) {
        fputs("Diagnostic init must run as PID1; no mounts performed.\n", stderr);
        return 1;
    }
    console_fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    kmsg_fd = open("/dev/kmsg", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    log_line("%s entering PID1", identity);
    mount_virtual("devtmpfs", "/dev", MS_NOSUID | MS_NOEXEC);
    if (console_fd >= 0)
        close(console_fd);
    if (kmsg_fd >= 0)
        close(kmsg_fd);
    console_fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    kmsg_fd = open("/dev/kmsg", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    log_line("%s logging console=%d kmsg=%d", identity, console_fd >= 0, kmsg_fd >= 0);
    mount_virtual("proc", "/proc", MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_RDONLY);
    mount_virtual("sysfs", "/sys", MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_RDONLY);
    struct utsname info;
    if (uname(&info) == 0)
        log_line("%s uname: %s %s %s %s", identity, info.sysname, info.release, info.version, info.machine);
    else
        log_line("%s uname failed: %s", identity, strerror(errno));
    print_file("/proc/cmdline");
    print_file("/proc/meminfo");
    log_line("%s ready; virtual filesystems only; no storage mounts", identity);
    unsigned long beat = 0;
    for (;;) {
        struct timespec delay = { .tv_sec = 5, .tv_nsec = 0 };
        while (nanosleep(&delay, &delay) < 0 && errno == EINTR)
            ;
        struct timespec uptime;
        if (clock_gettime(CLOCK_MONOTONIC, &uptime) == 0)
            log_line("%s heartbeat=%lu monotonic=%lld", identity, ++beat, (long long)uptime.tv_sec);
        else
            log_line("%s heartbeat=%lu clock unavailable", identity, ++beat);
    }
}
