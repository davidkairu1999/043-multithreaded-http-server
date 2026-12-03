#include "io_faults.h"
#include <errno.h>
#include <string.h>

static const unsigned char *input;
static size_t input_length, input_offset, read_limit, write_limit;
static unsigned char output[8192];
static size_t output_length, read_calls, write_calls, poll_calls;
static int read_interrupts, write_interrupts, poll_interrupts;
static int read_failure, write_failure, poll_failure, timed_out, zero_write;

void io_fault_reset(void)
{
    input = NULL;
    input_length = input_offset = output_length = 0;
    read_limit = write_limit = sizeof(output);
    read_calls = write_calls = poll_calls = 0;
    read_interrupts = write_interrupts = poll_interrupts = 0;
    read_failure = write_failure = poll_failure = timed_out = zero_write = 0;
}
void io_fault_input(const void *data, size_t length) { input = data; input_length = length; input_offset = 0; }
void io_fault_limits(size_t reads, size_t writes) { read_limit = reads; write_limit = writes; }
void io_fault_interrupts(int reads, int writes, int polls)
{ read_interrupts = reads; write_interrupts = writes; poll_interrupts = polls; }
void io_fault_errors(int reads, int writes, int polls)
{ read_failure = reads; write_failure = writes; poll_failure = polls; }
void io_fault_timeout(void) { timed_out = 1; }
void io_fault_zero_write(void) { zero_write = 1; }
const unsigned char *io_fault_output(size_t *length) { *length = output_length; return output; }
size_t io_fault_read_calls(void) { return read_calls; }
size_t io_fault_write_calls(void) { return write_calls; }
size_t io_fault_poll_calls(void) { return poll_calls; }

ssize_t io_test_recv(int fd, void *buffer, size_t length, int flags)
{
    (void)fd; (void)flags; ++read_calls;
    if (read_interrupts > 0) { --read_interrupts; errno = EINTR; return -1; }
    if (read_failure) { errno = read_failure; read_failure = 0; return -1; }
    size_t amount = input_length - input_offset;
    if (amount > length) amount = length;
    if (amount > read_limit) amount = read_limit;
    if (amount != 0) memcpy(buffer, input + input_offset, amount);
    input_offset += amount;
    return (ssize_t)amount;
}

ssize_t io_test_send(int fd, const void *buffer, size_t length, int flags)
{
    (void)fd; (void)flags; ++write_calls;
    if (write_interrupts > 0) { --write_interrupts; errno = EINTR; return -1; }
    if (write_failure) { errno = write_failure; write_failure = 0; return -1; }
    if (zero_write) return 0;
    size_t amount = length < write_limit ? length : write_limit;
    if (amount > sizeof(output) - output_length) { errno = ENOBUFS; return -1; }
    memcpy(output + output_length, buffer, amount);
    output_length += amount;
    return (ssize_t)amount;
}

int io_test_poll(struct pollfd *descriptors, nfds_t count, int timeout)
{
    (void)timeout; ++poll_calls;
    if (poll_interrupts > 0) { --poll_interrupts; errno = EINTR; return -1; }
    if (poll_failure) { errno = poll_failure; poll_failure = 0; return -1; }
    if (timed_out) return 0;
    for (nfds_t i = 0; i < count; ++i) descriptors[i].revents = descriptors[i].events;
    return (int)count;
}
