# Benchmark report — 23 December 2026

The first part is macOS. [Linux](#linux) is at the end.

`bpip` at `331bca4` for cached packages and `b8a432c` for first installs, `uv 0.14.0`, `pip 26.1.2`. Apple M1 Pro, APFS, Python 3.14.3, Wi-Fi.
The machine was in normal use (load average 8–14), so small differences are not meaningful.

**On macOS with packages cached, `bpip` beats `uv` in every workload. On a first install, `uv` is still 1.3x faster.**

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

## Linux

`bpip` at `de7badc`, one run on each of GitHub's 4-core Ubuntu 24.04 runners: ext4, Python 3.14,
`uv 0.14.0`, `pip 26.1.2`. [Full log](https://github.com/tryalan-ai/bpip/actions/runs/51365525545).

**`bpip` is 1.4x to 8.8x faster than `uv` at cached installs. With bytecode the two are level, and `uv`
is slightly ahead at resolving and first installs.**

| Workload (mean) | x86_64 `pip` | `uv` | `bpip` | vs `uv` | arm64 `pip` | `uv` | `bpip` | vs `uv` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `list` (30 pkgs) | 256.1 ms | 7.4 ms | **1.5 ms** | 4.97x | 230.0 ms | 7.6 ms | **1.8 ms** | 4.28x |
| `freeze` (30 pkgs) | 277.2 ms | 7.0 ms | **1.5 ms** | 4.83x | 250.5 ms | 7.8 ms | **2.3 ms** | 3.31x |
| `check` (30 pkgs) | 291.5 ms | 7.7 ms | **1.5 ms** | 5.24x | 271.5 ms | 8.4 ms | **1.7 ms** | 4.84x |
| Install `requests` (5 pkgs) | 938.3 ms | 72.1 ms | **8.2 ms** | 8.78x | 883.0 ms | 69.7 ms | **8.2 ms** | 8.53x |
| Install `black` (7 pkgs) | 958.9 ms | 71.7 ms | **14.3 ms** | 5.02x | 901.0 ms | 69.0 ms | **9.5 ms** | 7.26x |
| Install `trio.lock.txt` (29 pkgs) | 2,090.8 ms | 98.4 ms | **70.6 ms** | 1.39x | 2,061.0 ms | 88.9 ms | **63.0 ms** | 1.41x |
| Same, compiling bytecode | 4,871.1 ms | 1,390.3 ms | 1,387.4 ms | 1.00x | 4,316.7 ms | **723.4 ms** | 759.3 ms | 0.95x |
| Resolve `trio.in` (29 pkgs) | 1,304.4 ms | **12.0 ms** | 13.5 ms | 0.89x | 1,391.7 ms | **12.8 ms** | 13.5 ms | 0.95x |

First install with an empty cache, 29 pinned packages, nine rounds, tools taking turns:

| Tool | x86_64 median | Range | arm64 median | Range |
|---|---:|---:|---:|---:|
| `uv` | **0.48 s** | 0.42–0.57 s | **0.52 s** | 0.49–0.72 s |
| `bpip` | 0.51 s | 0.45–0.61 s | 0.57 s | 0.43–0.81 s |
| `pip` | 3.46 s | 2.35–5.01 s | 3.81 s | 3.22–5.11 s |

### Linux after iteration 11

Same workflow at `d934d0f`, which moved downloads to `libcurl`. [Full log](https://github.com/tryalan-ai/bpip/actions/runs/51368045215).
Each run gets a different machine, so compare tools within a run, not times between runs.

| Workload (mean) | x86_64 `pip` | `uv` | `bpip` | vs `uv` | arm64 `pip` | `uv` | `bpip` | vs `uv` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `list` (30 pkgs) | 263.4 ms | 8.3 ms | **1.7 ms** | 4.89x | 224.8 ms | 7.1 ms | **1.5 ms** | 4.65x |
| `freeze` (30 pkgs) | 285.9 ms | 10.7 ms | **1.8 ms** | 6.10x | 242.4 ms | 7.2 ms | **1.5 ms** | 4.69x |
| `check` (30 pkgs) | 303.3 ms | 9.1 ms | **1.7 ms** | 5.24x | 254.9 ms | 7.8 ms | **1.5 ms** | 5.11x |
| Install `requests` (5 pkgs) | 933.7 ms | 78.8 ms | **8.9 ms** | 8.82x | 813.9 ms | 67.6 ms | **7.5 ms** | 9.07x |
| Install `black` (7 pkgs) | 934.6 ms | 76.2 ms | **16.4 ms** | 4.64x | 822.0 ms | 66.0 ms | **8.5 ms** | 7.77x |
| Install `trio.lock.txt` (29 pkgs) | 2,172.2 ms | 122.0 ms | **105.3 ms** | 1.16x | 1,840.6 ms | 87.4 ms | **62.2 ms** | 1.41x |
| Same, compiling bytecode | 5,156.1 ms | **1,475.5 ms** | 1,515.8 ms | 0.97x | 4,142.1 ms | **735.7 ms** | 747.3 ms | 0.98x |
| Resolve `trio.in` (29 pkgs) | 1,189.3 ms | **13.6 ms** | 14.4 ms | 0.95x | 1,172.1 ms | **12.5 ms** | 13.1 ms | 0.95x |

| First install | x86_64 median | Range | arm64 median | Range |
|---|---:|---:|---:|---:|
| `uv` | **0.53 s** | 0.46–0.56 s | **0.42 s** | 0.41–0.66 s |
| `bpip` | 0.60 s | 0.51–0.81 s | 0.61 s | 0.40–0.81 s |
| `pip` | 2.59 s | 2.49–3.20 s | 3.04 s | 2.86–4.56 s |

## Repeat it

```sh
./bench/run_benchmarks.sh                                 # prepares the workload
python3 bench/bench_table.py --with-pip                   # cached table
./bench/cold_install.sh bench/trio.lock.txt 9             # first install
gh workflow run benchmark.yml                             # Linux, results in the run summary
```
