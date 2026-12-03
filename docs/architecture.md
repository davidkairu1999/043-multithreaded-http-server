# Architecture and invariants

## Data flow

```text
IPv4 loopback listener                 SIGINT / SIGTERM
         |                                   |
acceptor owns accepted descriptor      async-safe self-pipe write
         |                                   |
         +---- bounded FIFO queue ---- main poll wakes and stops accepting
                   |
          mutex + condition variable
                   |
          fixed worker pool
                   |
 bounded parser -> fixed response -> deadline-aware send -> close
```

`main.c` validates explicit options. `server.c` owns the listener and signal
lifecycle. `pool.c` owns queue synchronization and accepted descriptor cleanup.
`http.c` parses bounded byte spans without unaligned casts or unbounded string
reads. `io.c` implements partial nonblocking socket operations and absolute
monotonic deadlines.

## Queue ownership and concurrency

`Pool` has fixed arrays for eight thread handles and 32 `Client` records.
Configured capacities may be smaller. A `Client` contains its descriptor and
absolute deadline. Queue indices, count, stopping state and internal error state
are protected by one mutex. The condition predicate is `count > 0 || stopping`;
workers recheck it in a loop after every wakeup.

Successful submission transfers descriptor ownership from the acceptor to the
pool. Rejected submission leaves ownership with the acceptor. A worker removes
one record while locked, serves it outside the lock, and closes its descriptor
exactly once. The callback never closes that descriptor. FIFO describes dequeue
order, not callback start or completion order across different workers.

The pool accepts an in-process handler function pointer so deterministic tests
can gate active workers with condition variables. The production handler is
fixed at startup and never accepts user-supplied code. `pool_finish` may be
called only after producers stop; callers must not use the pool concurrently
with destruction. Failed thread creation joins successfully started workers.

## Deadlines and shutdown

All sockets and the self-pipe are nonblocking and close-on-exec. `io_now_ms`
checks conversion to signed 64-bit milliseconds. The acceptor checks deadline
addition. Every read/write checks remaining time; poll waits use the remaining
budget and recalculate after EINTR. Queue waiting consumes the same budget.

SIGINT and SIGTERM are blocked using `pthread_sigmask` before worker creation.
Workers inherit the mask; the accepting thread restores its previous mask.
Its handler preserves errno, records a `sig_atomic_t` stop flag, and writes one
byte to the nonblocking self-pipe. A full pipe is already readable, so a failed
EAGAIN write still leaves a wakeup available. The pipe closes the check/poll
signal race.

Shutdown closes the listener, marks the queue stopping, broadcasts, drains and
joins. A queued connection that has expired is closed immediately by its
worker. Therefore accepted work cannot acquire a fresh timeout during shutdown.
Pending termination signals are consumed while blocked before old dispositions
are restored. The process does not cancel threads or expose job-control APIs.

## Parsing and response rules

Parsing returns incomplete, a specific error status, or 200 for a syntactically
accepted request. It does not read beyond supplied length. ASCII validation,
CRLF checks, first-header-terminator detection and exact length checks precede
field extraction. Repeated Content-Length and all Transfer-Encoding fields are
rejected. A zero-only check accepts bounded zero lengths without integer parsing.

HTTP method names and header names use the token character set. Supported
methods are case-sensitive GET and HEAD. Host uses the narrower syntax described
in the README. URI targets must start with `/`; percent escapes require two hex
digits, but escapes are never decoded. Unknown literal routes receive 404.

Responses come entirely from fixed synthetic literals. `snprintf` output is
checked before appending a body. The response helper NUL-terminates its buffer
for callers, but returns a wire length excluding that terminator. HEAD omits
the body while retaining its GET-equivalent length.

The framing and Host decisions follow the relevant principles of
[RFC 9112 sections 3, 5 and 6](https://www.rfc-editor.org/rfc/rfc9112.html);
HEAD/Content-Length behavior follows
[RFC 9110 section 8.6](https://www.rfc-editor.org/rfc/rfc9110.html#section-8.6).
The deliberately restricted subset is documented rather than claiming full
HTTP conformance.

## Limitations and decisions

There is no TLS, keep-alive, request body processing, arbitrary route dispatch,
filesystem access, metrics, public interface, or production-security claim.
SIGPIPE is ignored once for the process while the server runs, avoiding reliance
on platform-specific send flags. POSIX `accept`/`fcntl` and `pipe`/`fcntl` keep
Linux and macOS code shared. The single acceptor has no concurrent fork/exec
path, so close-on-exec setup does not introduce an application descriptor race.

Post-header bytes that arrive after parsing cannot be classified reliably before
the response; they are discarded on close. Request deadlines bound cooperative
I/O waits, not arbitrary OS scheduling pauses. Sanitizers inspect exercised
paths and do not establish freedom from every concurrency or memory defect.
