# Project 043 — Multithreaded HTTP Server

A C17 educational HTTP server with a fixed pthread worker pool, bounded FIFO
connection queue, defensive request parsing, and monotonic request deadlines.
It binds **only `127.0.0.1`** and serves generated data. There is no filesystem
serving, upload handling, forwarding, public deployment, or production-security
claim.

## Reproducible build and use

Requirements: Clang or GCC, Make, POSIX sockets/pthreads, and Python 3.10+ for
the standard-library test harness. LLVM coverage additionally requires
`llvm-profdata` and `llvm-cov` matching Clang. No external runtime or Python
packages are required.

```sh
git clone https://github.com/davidkairu1999/043-multithreaded-http-server.git
cd 043-multithreaded-http-server
make all
./build/http-server --port 0 --workers 2 --queue 8 --timeout-ms 1000
```

The readiness line is `LISTENING 127.0.0.1 PORT`, with the actual ephemeral
port. Only connect to this owned server. SIGINT or SIGTERM stops acceptance,
drains accepted work within its existing request deadlines, and joins workers.
The process does not run external commands.

`--port` is required. `--workers` accepts 1–8; `--queue` accepts 1–32;
`--timeout-ms` accepts 100–10,000. Their defaults are 2, 8, and 1,000. Duplicate,
unknown, malformed, and out-of-range options are rejected.

```sh
make debug     # separate unoptimized binary
make test      # C unit tests and real executable integration
make asan      # separate AddressSanitizer build
make ubsan     # separate UndefinedBehaviorSanitizer build
make tsan      # separate ThreadSanitizer probe and suite
make coverage  # actual LLVM line and branch coverage
make demo      # synthetic requests to an owned ephemeral loopback server
```

Normal and debug compilation enable `-Wall -Wextra -Wpedantic -Werror`.
`make CC=gcc all test` selects GCC; measured coverage uses Clang. Linux CI runs
from checkout. Local macOS results and actual limitations are recorded in
[verification](docs/verification.md).

## HTTP subset

| Route | GET representation | HEAD behavior |
| --- | --- | --- |
| `/` | Short server description | Same length, no body |
| `/health` | `ok` followed by a newline | Same length, no body |
| `/data` | Synthetic project number and prime-number array | Same length, no body |
| Other valid targets | 404 text response | Same length, no body |

Every response uses `Connection: close` and a measured byte `Content-Length`.
Only HTTP/1.1 and GET/HEAD are supported. Requests have at most 4,096 header
bytes, 32 fields, and a 128-byte origin-form target. Field names are
case-insensitive. Request lines use exactly one space between components.

Exactly one Host field is required. The intentionally narrow Host syntax is
ASCII letters, digits, dots and hyphens, optionally followed by a decimal port
between 0 and 65,535. IPv6 literals, internationalized names, percent-encoded
host names, user information and whitespace within Host are unsupported.

No request bodies are accepted: Content-Length must be absent or a single
all-zero decimal value. Duplicate lengths, Transfer-Encoding, Expect, Upgrade,
folded fields, invalid controls and malformed framing are rejected. Oversized
headers receive 431; unsupported methods receive 405; other HTTP versions
receive 505. Invalid syntax receives 400.

Targets are matched literally. There is no percent decoding, query processing,
path traversal, or filesystem mapping. Extra bytes already buffered after the
header terminator are rejected. Bytes arriving later are discarded when the
connection closes; the server cannot promise to detect those before responding.
This is a documented subset, not a complete HTTP implementation.

## Resource and failure behavior

The absolute deadline starts when a connection is accepted and includes queue
time, reads and writes. Slow incomplete requests expire without a promised
error response. Reads and writes handle short transfers, EINTR and EAGAIN.
Full queues receive a best-effort 503 with a separate 10 ms write budget, then
close; an unreadable peer may receive only a partial response or no response.

The queue is FIFO; parallel execution and completion order are not guaranteed.
There are at most eight active workers, 32 queued sockets, and one connection
being accepted/rejected. Threads use their platform-default bounded stacks.
Shutdown uses deadlines and synchronization, not cancellation or busy spinning;
OS scheduling means the bound is not a real-time guarantee.

## Evidence and learning

- [Architecture, invariants and ownership](docs/architecture.md)
- [Learning guide and independent challenge](docs/learning-guide.md)
- [Measured verification](docs/verification.md) and [machine-readable results](docs/verification.json)
- [Actual terminal demonstration](docs/demo.txt)
- [Structured project report](docs/project-report.md)

Documentation review, personal walkthrough and independently implemented change
remain pending. **Reserved challenge:** synchronized per-route counts and
latency metrics. Those features are intentionally unimplemented.
