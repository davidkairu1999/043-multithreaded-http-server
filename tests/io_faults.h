#ifndef PROJECT100_IO_FAULTS_H
#define PROJECT100_IO_FAULTS_H
#include <poll.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/types.h>

void io_fault_reset(void);
void io_fault_input(const void *data, size_t length);
void io_fault_limits(size_t read_limit, size_t write_limit);
void io_fault_interrupts(int reads, int writes, int polls);
void io_fault_errors(int read_error, int write_error, int poll_error);
void io_fault_timeout(void);
void io_fault_zero_write(void);
const unsigned char *io_fault_output(size_t *length);
size_t io_fault_read_calls(void);
size_t io_fault_write_calls(void);
size_t io_fault_poll_calls(void);
ssize_t io_test_recv(int fd, void *buffer, size_t length, int flags);
ssize_t io_test_send(int fd, const void *buffer, size_t length, int flags);
int io_test_poll(struct pollfd *descriptors, nfds_t count, int timeout);

/* Applied only to the io.c test object, after system declarations. */
#ifdef P100_IO_FAULT_WRAP
#define recv io_test_recv
#define send io_test_send
#define poll io_test_poll
#endif
#endif
