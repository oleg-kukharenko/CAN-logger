#define _GNU_SOURCE
#include "emu_io.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/can.h>
#include <net/if.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

uint64_t emu_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

void emu_log(const char *fmt, ...)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    printf("%lld ", (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    fflush(stdout);
}

int emu_can_open(const char *ifname)
{
    int fd = socket(PF_CAN, SOCK_RAW, CAN_RAW);
    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", ifname);
    if (fd < 0 || ioctl(fd, SIOCGIFINDEX, &ifr) < 0) {
        perror(ifname);
        if (fd >= 0) close(fd);
        return -1;
    }
    struct sockaddr_can addr = {.can_family = AF_CAN, .can_ifindex = ifr.ifr_ifindex};
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        perror("bind");
        close(fd);
        return -1;
    }
    return fd;
}

int emu_fifo_open(const char *path)
{
    unlink(path);
    if (mkfifo(path, 0660) < 0) {
        perror(path);
        return -1;
    }
    int fd = open(path, O_RDWR | O_NONBLOCK);
    if (fd < 0) perror(path);
    return fd;
}

void emu_fifo_read(int fd, emu_line_buf *b, void (*on_line)(char *line))
{
    char c;
    while (read(fd, &c, 1) == 1) {
        if (c == '\n') {
            b->buf[b->len] = 0;
            if (b->len) on_line(b->buf);
            b->len = 0;
        } else if (b->len + 1 < sizeof b->buf) {
            b->buf[b->len++] = c;
        }
    }
}

int emu_fifo_send(const char *path, const char *line)
{
    int fd = open(path, O_WRONLY | O_NONBLOCK);
    if (fd < 0) return -1;
    char text[256];
    int n = snprintf(text, sizeof text, "%s\n", line);
    int rc = n > 0 && (size_t)n < sizeof text && write(fd, text, (size_t)n) == n ? 0 : -1;
    int saved = errno;
    close(fd);
    errno = saved;
    return rc;
}
