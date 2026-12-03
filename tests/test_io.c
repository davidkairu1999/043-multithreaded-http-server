#include "io.h"
#include "io_faults.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static size_t checks, cases;
#define CHECK(expr) do { ++checks; if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

static int64_t deadline(void)
{
    int64_t now = io_now_ms(); CHECK(now > 0); return now + 2000;
}

static void partial_reads_and_eintr(void)
{
    const char request[] = "GET /health HTTP/1.1\r\nHost: synthetic.test\r\n\r\n";
    unsigned char buffer[HTTP_MAX_HEADER_BYTES]; size_t length = 0;
    io_fault_reset(); io_fault_input(request, sizeof(request) - 1);
    io_fault_limits(3, 3); io_fault_interrupts(1, 0, 1); io_fault_errors(EAGAIN, 0, 0);
    CHECK(io_read_request(123, buffer, &length, deadline()) == 200);
    CHECK(length == sizeof(request) - 1);
    CHECK(memcmp(buffer, request, length) == 0);
    CHECK(io_fault_read_calls() > 2);
    CHECK(io_fault_poll_calls() > 1);
}

static void partial_writes_and_eintr(void)
{
    const char message[] = "synthetic-response-with-many-short-writes";
    io_fault_reset(); io_fault_limits(3, 2); io_fault_interrupts(0, 1, 1); io_fault_errors(0, EAGAIN, 0);
    CHECK(io_send_all(123, message, sizeof(message) - 1, deadline()) == 0);
    size_t length; const unsigned char *output = io_fault_output(&length);
    CHECK(length == sizeof(message) - 1);
    CHECK(memcmp(output, message, length) == 0);
    CHECK(io_fault_write_calls() > 2);
    CHECK(io_fault_poll_calls() > 1);
}

static void empty_and_incomplete_eof(void)
{
    unsigned char buffer[HTTP_MAX_HEADER_BYTES]; size_t length = 123;
    io_fault_reset();
    CHECK(io_read_request(123, buffer, &length, deadline()) == 0);
    CHECK(length == 0);
    const char partial[] = "GET / HTTP/1.1\r\nHost:";
    io_fault_reset(); io_fault_input(partial, sizeof(partial) - 1);
    CHECK(io_read_request(123, buffer, &length, deadline()) == 400);
    CHECK(length == sizeof(partial) - 1);
}

static void deadlines(void)
{
    unsigned char buffer[HTTP_MAX_HEADER_BYTES]; size_t length = 0;
    io_fault_reset(); errno = 0;
    CHECK(io_read_request(123, buffer, &length, io_now_ms() - 1) == -1);
    CHECK(errno == ETIMEDOUT);
    io_fault_reset(); io_fault_timeout(); io_fault_errors(0, EAGAIN, 0); errno = 0;
    CHECK(io_send_all(123, "x", 1, deadline()) == -1);
    CHECK(errno == ETIMEDOUT);
    io_fault_reset(); io_fault_timeout(); io_fault_errors(EAGAIN, 0, 0); errno = 0;
    CHECK(io_read_request(123, buffer, &length, deadline()) == -1);
    CHECK(errno == ETIMEDOUT);
}

static void fatal_io_errors(void)
{
    unsigned char buffer[HTTP_MAX_HEADER_BYTES]; size_t length = 0;
    io_fault_reset(); io_fault_errors(EIO, 0, 0);
    CHECK(io_read_request(123, buffer, &length, deadline()) == -1);
    CHECK(errno == EIO);
    io_fault_reset(); io_fault_errors(0, EPIPE, 0);
    CHECK(io_send_all(123, "x", 1, deadline()) == -1);
    CHECK(errno == EPIPE);
    io_fault_reset(); io_fault_errors(0, EAGAIN, EBADF);
    CHECK(io_send_all(123, "x", 1, deadline()) == -1);
    CHECK(errno == EBADF);
    io_fault_reset(); io_fault_zero_write();
    CHECK(io_send_all(123, "x", 1, deadline()) == -1);
}

static void retry_would_block(void)
{
    const char request[] = "GET / HTTP/1.1\r\nHost: a\r\n\r\n";
    unsigned char buffer[HTTP_MAX_HEADER_BYTES]; size_t length = 0;
    io_fault_reset(); io_fault_input(request, sizeof(request) - 1); io_fault_errors(EAGAIN, 0, 0);
    CHECK(io_read_request(123, buffer, &length, deadline()) == 200);
    io_fault_reset(); io_fault_errors(0, EAGAIN, 0);
    CHECK(io_send_all(123, "xyz", 3, deadline()) == 0);
    CHECK(io_fault_write_calls() == 2);
}

static void oversized_and_extra_input(void)
{
    unsigned char buffer[HTTP_MAX_HEADER_BYTES], too_large[HTTP_MAX_HEADER_BYTES];
    memset(too_large, 'a', sizeof(too_large));
    size_t length = 0;
    io_fault_reset(); io_fault_input(too_large, sizeof(too_large));
    CHECK(io_read_request(123, buffer, &length, deadline()) == 431);
    const char extra[] = "GET / HTTP/1.1\r\nHost: a\r\n\r\nbody";
    io_fault_reset(); io_fault_input(extra, sizeof(extra) - 1);
    CHECK(io_read_request(123, buffer, &length, deadline()) == 400);
}

static void real_nonblocking_descriptor(void)
{
    int descriptors[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, descriptors) == 0);
    CHECK(io_nonblocking(descriptors[0]) == 0);
    CHECK((fcntl(descriptors[0], F_GETFL) & O_NONBLOCK) != 0);
    CHECK(close(descriptors[0]) == 0);
    CHECK(close(descriptors[1]) == 0);
    CHECK(io_nonblocking(-1) == -1);
}

static void run(const char *name, void (*test)(void))
{
    test(); ++cases; printf("I/O case %zu: %s passed\n", cases, name);
}

int main(void)
{
    run("partial reads and EINTR", partial_reads_and_eintr);
    run("partial writes and EINTR", partial_writes_and_eintr);
    run("empty and incomplete EOF", empty_and_incomplete_eof);
    run("monotonic deadlines", deadlines);
    run("fatal I/O errors", fatal_io_errors);
    run("retry EAGAIN", retry_would_block);
    run("oversized and extra input", oversized_and_extra_input);
    run("real nonblocking descriptor", real_nonblocking_descriptor);
    printf("I/O cases: %zu; assertions: %zu passed\n", cases, checks);
    return 0;
}
