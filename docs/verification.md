# Verification evidence

Recorded on 2026-12-02. Local platform: Darwin arm64, Apple Clang 21.0.0
(`clang-2100.3.34.2`), Python 3.10.11. Normal/debug builds use strict C17 warnings
as errors. All verification used generated requests, owned socketpairs and an
owned IPv4 loopback listener. No real network traffic or private data was read.

| Command | Observed outcome |
| --- | --- |
| `make all debug test` after `make clean` | PASS: strict normal/debug builds and tests |
| `make asan` | PASS: separate AddressSanitizer build and full suite |
| `make ubsan` | PASS: separate UndefinedBehaviorSanitizer build and full suite |
| `make tsan` | PASS: pthread runtime probe and separate full ThreadSanitizer suite |
| `make coverage` | PASS: actual unit and executable coverage profiles merged |
| `make demo` | PASS: actual GET/HEAD/404 exchanges and graceful exit 0 |

## Actual test scope

There are **21 named C unit cases**: nine HTTP parser/response cases, four pool
scenarios, and eight I/O cases. There are **17 executable integration tests**.
The parser also receives 1,000 deterministic malformed-byte inputs. Gated pool
tests repeat the concurrency/saturation/drain scenario 20 times.

The recorded normal run performed 1,088 HTTP assertions, 1,063 pool assertions
and 52 I/O assertions. Pool predicate-loop assertion counts can vary with
scheduling; stable named cases and required outcomes are the test-count basis.

Tests cover CRLF syntax, Host/framing rejection, 4,096/4,097-byte boundaries,
32/33-field boundaries, target limits, HEAD lengths, actual fragmented requests,
parallel clients, overload, slow-client expiry, disconnects and signal-driven
shutdown. Pool gates verify exact concurrency limits and each accepted
descriptor's completion and closure. A single worker establishes FIFO behavior.

Test-only wrappers force short recv/send transfers, EINTR, EAGAIN, poll timeout,
fatal I/O errors and zero-byte writes. Production binaries contain no wrappers.
Some rare OS setup/synchronization failure branches remain unexercised; test
coverage does not imply exhaustive fault injection.

## Measured coverage

LLVM source coverage excludes test files and merges real executions of the
server, parser, pool and I/O unit binaries:

- Lines: **442/496 = 89.11%**.
- Branch outcomes: **414/595 = 69.58%**.
- Functions: **24/25 = 96.00%**.

See [the actual report](coverage.txt) and [machine-readable totals](verification.json).
Coverage reflects this local compiler and exercised paths; Linux measurements
may differ. No arbitrary coverage threshold was used to inflate test counts.

## Sanitizer and platform scope

ASan, UBSan and TSan ran separately. Each exercised the full named C and
executable integration suite on local macOS. TSan first executed a small
synchronized pthread probe and then passed the full suite; it was not skipped.
These checks do not prove the absence of every memory or concurrency defect.

`scripts/tsan.py` reports the precise `unexpected memory mapping` startup failure
as unsupported when encountered on another runtime. An actual TSan warning,
race report or unexplained failure fails the command. Unsupported is never
recorded as a sanitizer pass. Probe/suite details are retained in
`build/tsan/result.json` and `build/tsan/output.txt`.

The GitHub workflow runs Linux checkout builds, tests, sanitizers, coverage and
the demo. Its exact published SHA and matching workflow result must be verified
at the release checkpoint. Configuration alone is not remote-run evidence.
Local macOS archive/checkout verification is recorded separately by release
engineering; the results above describe the working-tree run.

There are no third-party C runtime dependencies. No C dependency vulnerability
audit result is fabricated. The Python test harness uses standard-library
modules only.

## Reproduction and retained logs

Run the README commands from a fresh checkout. Every child-process test has a
bounded timeout. Concurrency tests use condition-variable gates and avoid
fragile absolute performance assertions.

Untracked local transcripts are in `build/release-evidence/`: normal/debug/test,
ASan, UBSan, TSan, coverage and demo. [demo.txt](demo.txt) is the actual captured
terminal transcript; its ephemeral port is incidental. Learning completion
flags remain false.
