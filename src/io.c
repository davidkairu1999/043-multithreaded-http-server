#define _POSIX_C_SOURCE 200809L
#include "io.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>

int64_t io_now_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return -1;
    if (now.tv_sec < 0 || (uintmax_t)now.tv_sec > (uintmax_t)(INT64_MAX - 999) / 1000U) {
        errno = EOVERFLOW;
        return -1;
    }
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

int io_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) return -1;
    return fcntl(fd, F_SETFD, FD_CLOEXEC);
}

static int remaining_ms(int64_t deadline)
{
    int64_t now = io_now_ms();
    if (now < 0) return -1;
    if (deadline <= now) { errno = ETIMEDOUT; return -1; }
    int64_t remaining = deadline - now;
    return remaining > INT_MAX ? INT_MAX : (int)remaining;
}

static int wait_ready(int fd, short events, int64_t deadline)
{
    for (;;) {
        int timeout = remaining_ms(deadline);
        if (timeout < 0) return -1;
        struct pollfd item = {fd, events, 0};
        int ready = poll(&item, 1, timeout);
        if (ready < 0) { if (errno == EINTR) continue; return -1; }
        if (ready == 0) { errno = ETIMEDOUT; return -1; }
        if (item.revents & POLLNVAL) { errno = EBADF; return -1; }
        if (item.revents & (events | POLLERR | POLLHUP)) return 0;
        errno = EIO;
        return -1;
    }
}

int io_send_all(int fd, const void *buffer, size_t length, int64_t deadline_ms)
{
    const unsigned char *bytes = buffer;
    size_t sent = 0;
    if (buffer == NULL && length != 0) { errno = EINVAL; return -1; }
    while (sent < length) {
        if (remaining_ms(deadline_ms) < 0) return -1;
        size_t chunk = length - sent;
        if (chunk > 65536) chunk = 65536;
        ssize_t count = send(fd, bytes + sent, chunk, 0);
        if (count > 0) { sent += (size_t)count; continue; }
        if (count == 0) { errno = EPIPE; return -1; }
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
        if (wait_ready(fd, POLLOUT, deadline_ms) < 0) return -1;
    }
    return 0;
}

int io_read_request(int fd, unsigned char data[HTTP_MAX_HEADER_BYTES],
                    size_t *length, int64_t deadline_ms)
{
    if (data == NULL || length == NULL) { errno = EINVAL; return -1; }
    *length = 0;
    for (;;) {
        if (remaining_ms(deadline_ms) < 0) return -1;
        ssize_t count = recv(fd, data + *length, HTTP_MAX_HEADER_BYTES - *length, 0);
        if (count > 0) {
            *length += (size_t)count;
            HttpRequest request;
            int status = http_parse(data, *length, &request);
            if (status != 0) return status;
            continue;
        }
        if (count == 0) return *length == 0 ? 0 : 400;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
        if (wait_ready(fd, POLLIN, deadline_ms) < 0) return -1;
    }
}
