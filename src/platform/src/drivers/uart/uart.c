/* SPDX-License-Identifier: Apache-2.0 */
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "uart.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* flock only covers cooperating programs. Check existing users before
 * changing line settings on the board's general-purpose UARTs. */
static int in_use(const char *path) {
    const char *name = strrchr(path, '/');
    if (!name || strncmp(name, "/ttyS", 5))
        return 0;
    FILE *consoles = fopen("/proc/consoles", "r");
    if (!consoles)
        return 1;
    char line[256], device[64];
    int busy = 0;
    while (fgets(line, sizeof line, consoles))
        if (sscanf(line, "%63s", device) == 1 && !strcmp(device, name + 1))
            busy = 1;
    fclose(consoles);
    struct stat uart;
    if (busy || stat(path, &uart) || !S_ISCHR(uart.st_mode))
        return 1;
    DIR *processes = opendir("/proc");
    if (!processes)
        return 1;
    struct dirent *process;
    while (!busy && (process = readdir(processes))) {
        size_t length = strspn(process->d_name, "0123456789");
        if (!length || length > 10 || process->d_name[length])
            continue;
        char directory[32];
        snprintf(directory, sizeof directory, "/proc/%.10s/fd", process->d_name);
        DIR *fds = opendir(directory);
        if (!fds)
            continue;
        struct dirent *entry;
        while ((entry = readdir(fds))) {
            struct stat file;
            if (entry->d_name[0] != '.' && !fstatat(dirfd(fds), entry->d_name, &file, 0) &&
                S_ISCHR(file.st_mode) && file.st_rdev == uart.st_rdev) {
                busy = 1;
                break;
            }
        }
        closedir(fds);
    }
    closedir(processes);
    return busy;
}
#endif

int rv_uart_open(rv_uart_t *port, const char *path) {
#ifdef __linux__
    if (in_use(path)) {
        port->fd = -1;
        errno = EBUSY;
        return -1;
    }
#endif
    port->fd = open(path, O_NOCTTY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW | O_RDWR);
    if (port->fd < 0)
        return -1;
    if (flock(port->fd, LOCK_EX | LOCK_NB) || tcgetattr(port->fd, &port->saved) ||
        ioctl(port->fd, TIOCEXCL) < 0) {
        close(port->fd);
        port->fd = -1;
        return -1;
    }
    struct termios raw = port->saved;
    cfmakeraw(&raw);
    raw.c_cflag &= ~(CSIZE | PARENB | CSTOPB | CRTSCTS);
    raw.c_cflag |= CS8 | CREAD | CLOCAL;
    raw.c_iflag &= ~(IXON | IXOFF | IXANY);
    raw.c_cc[VMIN] = raw.c_cc[VTIME] = 0;
    /* Some cross headers expose numeric baud rates while the board libc
     * expects the Linux termios encoding for cfset[io]speed. */
#if defined(__linux__) && defined(__B115200) && B115200 == 115200
    const speed_t baud = __B115200;
#else
    const speed_t baud = B115200;
#endif
    if (cfsetispeed(&raw, baud) || cfsetospeed(&raw, baud) || tcsetattr(port->fd, TCSANOW, &raw) ||
        tcflush(port->fd, TCIFLUSH)) {
        rv_uart_close(port);
        return -1;
    }
    return 0;
}

void rv_uart_close(rv_uart_t *port) {
    if (port->fd >= 0) {
        (void)tcsetattr(port->fd, TCSANOW, &port->saved);
        (void)ioctl(port->fd, TIOCNXCL);
        close(port->fd);
        port->fd = -1;
    }
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int rv_uart_send(rv_uart_t *port, const uint8_t *bytes, size_t size) {
    /* One deadline for the complete frame, including short writes and signals. */
    const int64_t deadline = now_ms() + 50;
    struct pollfd p = {.fd = port->fd, .events = POLLOUT};
    while (size) {
        int64_t left = deadline - now_ms();
        if (left <= 0)
            return -1;
        int rc = poll(&p, 1, (int)left);
        if (rc < 0 && errno == EINTR)
            continue;
        if (rc <= 0 || !(p.revents & POLLOUT))
            return -1;
        ssize_t n = write(port->fd, bytes, size);
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            continue;
        if (n <= 0)
            return -1;
        bytes += n;
        size -= (size_t)n;
    }
    return 0;
}

int rv_uart_receive(rv_uart_t *port, uint8_t *bytes, size_t size, int timeout_ms) {
    struct pollfd p = {.fd = port->fd, .events = POLLIN};
    int rc = poll(&p, 1, timeout_ms);
    if (!rc || (rc < 0 && errno == EINTR))
        return 0;
    if (rc < 0 || !(p.revents & POLLIN))
        return -1;
    ssize_t n = read(port->fd, bytes, size);
    if (n < 0 && (errno == EINTR || errno == EAGAIN))
        return 0;
    return n > 0 ? (int)n : -1;
}
