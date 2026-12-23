# Benchmark report — 23 December 2026

`bpip` at `331bca4` for cached packages and `b8a432c` for first installs, `uv 0.14.0`, `pip 26.1.2`. Apple M1 Pro, APFS, Python 3.14.3, Wi-Fi.
The machine was in normal use (load average 8–14), so small differences are not meaningful.

**With packages cached, `bpip` beats `uv` in every workload. On a first install, `uv` is still 1.3x faster.**

## Cached packages (mean)

| Workload | `pip` | `uv` | `bpip` | vs `pip` | vs `uv` |
|---|---:|---:|---:|---:|---:|
| `list` (30 pkgs) | 179.6 ms | 9.2 ms | **4.6 ms** | 39.0x | 1.99x |
| `freeze` (30 pkgs) | 207.4 ms | 9.2 ms | **4.0 ms** | 52.3x | 2.33x |
| `check` (30 pkgs) | 205.8 ms | 10.3 ms | **4.3 ms** | 47.3x | 2.37x |
| Install `requests` (5 pkgs) | 826.0 ms | 62.1 ms | **9.3 ms** | 88.9x | 6.69x |
| Install `black` (7 pkgs) | 904.1 ms | 60.8 ms | **11.0 ms** | 82.4x | 5.55x |
| Install `trio.lock.txt` (29 pkgs) | 2,722.7 ms | 150.5 ms | **81.4 ms** | 33.4x | 1.85x |
| Same, compiling bytecode | 4,221.1 ms | 505.2 ms | **452.4 ms** | 9.3x | 1.12x |
| Resolve `trio.in` (29 pkgs) | 1,938.4 ms | 19.8 ms | **12.2 ms** | 158.7x | 1.62x |

Installs skip bytecode unless noted, as `uv` does by default. `bpip` and `pip` compile it by default,
so the bytecode row is what a plain `bpip install` does.

`requests` and `black` were run twice. The first pass was disturbed for all three tools
(`bpip` 16.4 and 34.5 ms, `uv` 63.9 and 122.5 ms); the table shows the second.

## First install, empty cache

29 pinned packages, nine rounds, tools taking turns:

| Tool | Median | Range |
|---|---:|---:|
| `uv` | **1.45 s** | 1.25–14.81 s |
| `bpip` | 1.86 s | 1.57–12.76 s |
| `pip` | 8.83 s | 8.26–10.49 s |

`bpip` is 4.7x faster than `pip` and 1.3x slower than `uv`. One round stalled for `uv` and another for
`bpip`; both are kept in the ranges.

An earlier seven-round run at `331bca4`, on a quieter network, gave `uv` 1.17 s, `bpip` 1.73 s and
`pip` 6.91 s, a 1.5x gap to `uv`.

Cached speed did not change between those commits: over 60 alternating pairs of `424bb68` and `b8a432c`,
the 29-package install took 83.9 and 83.3 ms, and the resolve 13.1 and 13.0 ms.

## What each change gained

Medians from interleaved runs. The network varied through the day, so compare only within a row.

| Change | Before | After |
|---|---:|---:|
| Overlap lookups and downloads, fewer requests (first install) | 3.2–4.5 s | 2.0–2.2 s, one run 3.6 s |
| Same, unpinned `trio.in` (first install) | 4.89 s | 2.69 s |
| Read trusted certificates once, retry sooner (first install) | 2.14 s | 2.04 s |
| Lighter bytecode compile (cached install) | 545 ms | 477 ms |
| Prefetch over HTTP/2 (first install; `uv` 1.69 s in the same rounds) | 2.38 s | 1.73 s |

## Tried and dropped

- **More workers on one connection pool:** 24 took about twice as long as 6–10.
- **A private pool per worker:** slower at every size above 6.
- **Unpacking one wheel on several cores:** 32% faster for `babel` alone, about 11% slower for the
  29-package set.
- **Saving trusted certificates to disk:** would save about 200 ms, but anyone able to edit that
  file could intercept downloads. Not built.

## Remaining gap to `uv`

- Reading the macOS trust store takes about 200 ms before the first request.
- Large wheels are unpacked on one thread; `babel` takes about 150 ms at the end of the install.

Linux is built and tested in CI, but its speed has not been measured.

## Repeat it

```sh
./bench/run_benchmarks.sh                                 # prepares the workload
python3 bench/bench_table.py --with-pip                   # cached table
./bench/cold_install.sh bench/trio.lock.txt 9             # first install
```
