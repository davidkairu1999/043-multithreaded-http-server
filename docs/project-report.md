# Project 043 — Multithreaded HTTP Server

## Implemented functionality

A bounded C17 HTTP server accepts IPv4 loopback connections, serves GET and
HEAD for three fixed synthetic routes, validates request framing, and produces
correct status and byte-length responses. It uses a fixed pthread pool and
bounded FIFO queue, handles partial socket operations, enforces absolute
monotonic deadlines, rejects overload, and drains accepted work during shutdown.

## Architecture and important invariants

The acceptor owns each new descriptor until queue submission succeeds. The
pool then owns it through dequeue, handler execution and exactly one close.
Queue state is mutex-protected; condition variables are used in predicate loops.
Socket service executes outside the queue lock. Deadlines begin at acceptance,
so queue residence and fragmented reads cannot reset a client's lifetime.

The parser reads bounded byte spans and rejects ambiguous framing. All responses
derive from fixed literals. A self-pipe wakes the accept loop for SIGINT/SIGTERM;
workers inherit blocked termination signals, drain accepted work and are joined.
Maximum workers, queued connections, request size and lifetime are explicit.

## Verification and release evidence

The local clean build passed strict normal/debug compilation, 21 named C cases,
17 executable tests, 1,000 malformed parser inputs and 20 gated concurrency
stress repetitions. Separate ASan, UBSan and TSan full suites passed. LLVM
measured 442/496 source lines (89.11%) and 414/595 branch outcomes (69.58%).
The actual loopback demo verified GET, HEAD, 404 and graceful exit 0.

These measurements use Apple Clang 21 on arm64 macOS. See
[verification](verification.md), [structured results](verification.json),
[coverage report](coverage.txt), and [actual demo](demo.txt). Exact publication
SHA, public repository ownership and matching successful Linux workflow evidence
are recorded by the release checkpoint after verification. No remote success
is inferred from local tests or workflow configuration.

No third-party C vulnerability audit is claimed. The application and Python
test harness have no external runtime package dependencies.

## Decisions and limitations

The implementation deliberately supports only a strict HTTP/1.1 subset with
ASCII Host syntax, exact literal routes and zero request bodies. It has no TLS,
keep-alive, filesystem serving, forwarding, uploads, public binding, metrics or
production-security claim. Later unsolicited post-header bytes are discarded on
close. Saturation responses are best-effort and bounded; a slow peer may receive
an incomplete response. FIFO queueing does not guarantee parallel completion
order, and deadline-based draining is not a hard real-time guarantee.

Test coverage leaves some rare OS initialization and synchronization failures
unexercised. Sanitizer success is evidence about executed paths, not proof that
all possible memory or concurrency defects are absent.

## Learning and independent challenge

Documentation review, personal code walkthrough and independently implemented
change remain pending. The reserved challenge—synchronized per-route counts
and latency metrics—is intentionally unimplemented. The [learning guide](learning-guide.md)
contains source-reading order, predictions, debugging exercises and interview
questions.

## Evidence-based draft résumé bullet

Built a bounded C17/pthreads loopback HTTP server with defensive byte parsing,
FIFO worker admission, monotonic request deadlines and graceful shutdown;
verified protocol behavior and concurrent resource ownership through gated
unit tests, real socket integration, separate sanitizers and measured coverage.

This draft describes implemented functionality and recorded verification; it
does not claim personal mastery, independent learning completion or production use.
