# Iter 8 — Cold Cache

Every earlier iteration measured a warm cache. With an empty one, the 29-package `trio.lock.txt`
install took 39–44 s, against 1.7 s for `uv` and 8.6 s for `pip`.

## Cause

- About 87 requests ran one after another, each on a new connection.
- Roughly one connection attempt in ten was dropped on the test network. `bpip` waited up to 15 s
  on each; `uv` opens few connections, so it rarely noticed.
- Every connection read the macOS Keychain again for trusted certificates.

## Changes

- `http_prefetch.blood` fetches index pages and metadata in parallel, one dependency level at a
  time, then downloads and unpacks archives in parallel. It only fills caches: the solver and
  installer still make every decision and report every error.
- The first connection attempts get 1, 2 and 4 s before the full timeout.
- One keep-alive connection pool and one Keychain read serve the whole run.

Parallelism alone did not help (15–38 s): the stalled connections set the total time.

## Result

| Step | Cold `trio` 29p |
|---|---:|
| Before | 39–44 s |
| + parallel prefetch | 15–38 s |
| + connect retry | 4.8–7.7 s |
| + connection pool | 3.5–5.0 s |

Final comparison, five interleaved rounds: `uv` 1.72 s, `bpip` 3.68 s, `pip` 8.59 s (medians).

## Remaining gap to `uv`

Requests in flight are limited by the worker count (one per core, 10 here). Allowing more is the
next thing to try; it has not been measured.
