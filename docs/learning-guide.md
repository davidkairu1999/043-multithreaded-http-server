# Learning guide

Implementation is separate from learning completion. Documentation review,
personal code walkthrough and an independently implemented change remain
pending until actually performed and verified.

## Reading order

1. Read `include/http.h` and `src/http.c`: notice explicit byte lengths and parser
   results before following socket code.
2. Read `include/pool.h` and `src/pool.c`: trace descriptor ownership and the
   condition-variable predicate.
3. Read `src/io.c`: follow a short read, EINTR, EAGAIN and timeout separately.
4. Read `src/server.c`: follow startup, one accepted connection, overload and
   signal-driven shutdown.
5. Read `src/main.c` and the corresponding tests; rerun the terminal demo.

## New concepts

A worker pool bounds simultaneous application work. Its queue bounds accepted
work waiting for a worker. Neither bound alone limits how long a slow client can
occupy a worker, so each accepted connection also has a deadline.

A condition variable is a notification mechanism, not stored permission to run.
Workers hold the mutex while checking the queue and recheck the predicate after
waking. Work happens outside the mutex so one slow socket does not serialize all
workers.

TCP preserves a byte stream, not application messages. One recv can contain a
fraction of an HTTP header or extra bytes after it. One send can write fewer
bytes than requested. Explicit offsets and a shared deadline make those cases
visible in the code.

Monotonic time measures elapsed intervals without depending on wall-clock
adjustments. Starting the deadline at acceptance prevents queue residence from
giving a connection an extra timeout. The self-pipe converts a signal into an
event that can safely wake the accept loop.

## Prediction exercises

- With two gated workers and a queue of two, predict the fifth submission's
  outcome before running the saturation test.
- Predict HEAD `/data` Content-Length and compare it with actual GET bytes.
- Predict whether `Content-Length: 000`, two zero length fields, and
  `Transfer-Encoding: chunked` are accepted. Explain the differences.
- Predict the state of an expired queued socket during shutdown.
- Predict which ordering properties remain deterministic with four workers.

## Debugging exercises

- Temporarily break the partial-send offset in a private learning branch; find
  the test that detects repeated or missing bytes. Restore the change afterward.
- Trace a malformed request split across three TCP writes without assuming each
  write corresponds to one recv.
- Use the test gates to inspect the queue while all workers are occupied.
- Explain why replacing the condition predicate loop with `if` is unsafe.
- Explain why waiting a full timeout after every read would let a slow sender
  extend its total lifetime indefinitely.

## Interview questions

1. What exactly transfers ownership at successful queue submission?
2. Why can two FIFO-dequeued requests complete in reverse order?
3. How do EINTR and EAGAIN differ?
4. Why does an async signal handler avoid printf and mutex locking?
5. Why must HEAD Content-Length describe bytes that are not sent?
6. What can ASan, UBSan and TSan establish, and what remains unproven?
7. How does bounded draining differ from cancelling running threads?

## Reserved independent challenge — unimplemented

Add synchronized per-route request counts and latency metrics. Define when a
request is counted, what failures mean, and which monotonic timestamps define
latency. Protect shared counters; add deterministic concurrent tests and verify
that metrics do not change protocol behavior or shutdown ownership. Implement
this yourself after the walkthrough; do not mark it complete based on the MVP.
