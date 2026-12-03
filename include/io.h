#ifndef PROJECT100_IO_H
#define PROJECT100_IO_H

#include "http.h"
#include <stdint.h>

int64_t io_now_ms(void);
int io_nonblocking(int fd);
int io_send_all(int fd, const void *buffer, size_t length, int64_t deadline_ms);
/* Returns parser status, zero on empty EOF, or -1 with errno on I/O failure.
   Each deadline is absolute CLOCK_MONOTONIC time, shared by reads and writes. */
int io_read_request(int fd, unsigned char data[HTTP_MAX_HEADER_BYTES],
                    size_t *length, int64_t deadline_ms);

#endif
