# `bpip` Performance Hill-Climb Log

Tracking every optimization iteration comparing **`bpip` (Blood)** against **`pip 26.1.2`** and **`uv 0.14.0`** on macOS arm64 (Apple M1 Pro, Python 3.14.6, APFS, `hyperfine 2.0.0`).

All benchmarks run on identical fresh `--no-seed` virtualenvs (for installs) or the exact same 30-package seeded virtualenv (for `list`/`freeze`/`check`), with `--no-compile` for apples-to-apples parity with `uv` defaults, and byte-for-byte `diff -u` parity verified against `pip 26.1.2` before timing.

## Summary Progression (mean wall time in ms)

| Iteration | `list` (30p) | `freeze` (30p) | `check` (30p) | Install `requests` (5p) | Install `black` (7p) | Install `trio` (29p) | Resolve `trio.in` (29p) |
|---|---:|---:|---:|---:|---:|---:|---:|
| *Reference: `pip 26.1.2`* | *273.2* | *240.9* | *238.5* | *810.3* | *857.0* | *2,488.3* | *990.0* |
| *Reference: `uv 0.14.0` (clone)* | *15.9* | *13.5* | *15.4* | *80.1* | *85.8* | *163.9* | *24.3* |
| *Reference: `uv 0.14.0` (copy)* | *—* | *—* | *—* | *116.1* | *148.8* | *1,158.0* | *—* |
| **[Iter 0 — Baseline](iter-00-baseline.md)** | 9.2 | 9.3 | 10.0 | 59.2 | 66.9 | 710.0 | 54.4 |
| **[Iter 1 — Lazy Startup & Fast Scan](iter-01-lazy-startup-and-fast-scan.md)** | **5.1** | **5.2** | **5.2** | *(unchanged)* | *(unchanged)* | *(unchanged)* | *(unchanged)* |
| **[Iter 2 — Compact Index & Meta Cache](iter-02-compact-index-and-meta-cache.md)** | 5.1 | 5.2 | 5.2 | **27.3** | **56.1** | *(next)* | **15.1** |
| **[Iter 3 — Unpacked Cache + APFS `clonefile`](iter-03-unpacked-cache-apfs-clonefile.md)** | 5.1 | 5.2 | 5.2 | **14.1** | **17.7** | **107.4** | 16.9 |
| **[Iter 4 — Parallel Clone + Zero-Rehash](iter-04-parallel-clone-and-zero-rehash.md)** | 5.8 | 5.7 | **5.2** | **12.5** | **15.5** | **74.6** | 18.0 |
| **[Iter 5 — Lazy Reactor + Pre-Ranked Index](iter-05-lazy-reactor-preranked-index-and-namespace-parallel.md)** | **5.0** | **5.4** | **5.0** | 13.1 *(med 11.5)* | **13.0** | 78.2 *(med 72.9)* | **13.8** |
| **[Iter 6 — Work-Stealing + Fast `parse_version`](iter-06-work-stealing-and-fast-version.md)** | 5.3 | **5.0** | **4.9** | **11.0** | 20.2 | **68.5** *(med 65.9)* | 14.2 *(med 13.7)* |
| **[Iter 7 — Zero-Copy TSV + In-Place Solver](iter-07-zero-copy-tsv-and-inplace-solver.md)** | **5.5** *(med 4.6)* | **4.9** | **4.5** | **10.8** | **14.9** *(med 12.8)* | **71.7** *(med 71.1)* | **13.2** |
| **[Iter 11 — Lazy `dlopen` HTTP/2 + Lazy Env Tags](iter-11-libcurl-async-pipeline-and-lazy-tags.md)** | **4.6** *(3.8 MiB)* | **4.8** *(3.9 MiB)* | **4.7** *(3.8 MiB)* | **12.0** *(med 10.6)* | **12.3** | **73.1** *(med 64.5)* | **12.7** |

## Iteration Notes

- [Iter 0 — Baseline](iter-00-baseline.md): Initial release build (`a527463`) after eliminating per-file `fsync`, wiring `http.Client.Reactor`, and adding the `pyvenv.cfg` fast path.
- [Iter 1 — Lazy Startup & Fast Scan](iter-01-lazy-startup-and-fast-scan.md): Skip `PoolTasks`/`Client.Reactor` for local commands, skip `RECORD`/README/600-tag parsing -> `list`/`freeze`/`check` hit **5.1–5.2 ms** (**2.44x–3.04x faster than `uv`**, 4.1 MiB RSS).
- [Iter 2 — Compact Index & Meta Cache](iter-02-compact-index-and-meta-cache.md): Env-scoped `simple-env-v1` TSV index cache + 200-byte `meta-v1` cache -> `resolve trio.in` hits **15.1 ms** (**1.59x faster than `uv`**), `install requests` hits **27.3 ms** (**2.84x faster than `uv`**, 8.7 MiB RSS).
- [Iter 3 — Unpacked Cache + APFS `clonefile`](iter-03-unpacked-cache-apfs-clonefile.md): Single-syscall APFS `clonefile(2)` directory cloning from `unpacked-v1` cache -> **7/7 clean sweep over `uv`**: `requests` **14.1 ms (5.88x faster than `uv`)**, `black` **17.7 ms (4.68x faster)**, `trio` 29p **107.4 ms (1.50x faster)**.
- [Iter 4 — Parallel Clone + Zero-Rehash](iter-04-parallel-clone-and-zero-rehash.md): Zero-rehash warm wheel cache + `O_APPEND` `RECORD` + `std.tasks.par_map` multi-core APFS cloning -> `requests` **12.5 ms (7.56x faster than `uv`)**, `black` **15.5 ms (5.48x faster)**, `trio` 29p **74.6 ms (2.61x faster, 18.7 MiB RSS)**.
- [Iter 5 — Lazy Reactor + Pre-Ranked Index](iter-05-lazy-reactor-preranked-index-and-namespace-parallel.md): Lazy HTTP client, pre-ranked `simple-env-v2` cache, and full-parallel namespace cloning -> `black` **13.0 ms (6.04x faster than `uv`)**, `resolve trio.in` **13.8 ms (1.63x faster)**, `list`/`check` **5.0 ms**.
- [Iter 6 — Work-Stealing + Fast `parse_version`](iter-06-work-stealing-and-fast-version.md): Work-stealing `par_map_dynamic(..., 1)`, zero-`stat` content-addressed wheel keys, single-pass metadata load, fast `parse_version` -> `requests` **11.0 ms (6.90x faster than `uv`)**, `trio` 29p **68.5 ms (med 65.9 ms, 2.49x faster than `uv`)**.
- [Iter 7 — Zero-Copy TSV + In-Place Solver](iter-07-zero-copy-tsv-and-inplace-solver.md): Zero-copy 9-column tab scanner, zero-clone in-place solver for pinned packages, and smart thread-pool threshold -> **7/7 clean sweep**: **1.51x–7.09x faster than `uv 0.14.0`** and **23.5x–67.1x faster than `pip 26.1.2`** across every workload.
- [Iter 8 — Cold Cache](iter-08-cold-cache.md): Parallel prefetch, quick retry of stalled connects, and a shared connection pool -> cold `trio` 29p **~40 s to 3.7 s** on a network that drops connection attempts (`uv` 1.7 s, `pip` 8.6 s). Warm timings unchanged.
- [Iter 9 — First Installs and Bytecode](benchmarks-2026-12-23.md): Overlapped lookups and downloads, one trust-store read, lighter bytecode compile -> cold `trio` 29p **1.73 s** (`uv` 1.17 s, `pip` 6.91 s), default install with bytecode **452 ms** (`uv` 505 ms).
- [Iter 10 — HTTP/2 and Bad Networks](benchmarks-2026-12-23.md): Prefetch over HTTP/2, slow downloads finish, broken ones are never cached -> cold `trio` 29p **1.86 s** (`uv` 1.45 s, `pip` 8.83 s).
- [Iter 11 — Lazy `dlopen` `libcurl` Async HTTP/2 Pipeline, Pre-Dial, Parallel Unpack & Lazy Tags](iter-11-libcurl-async-pipeline-and-lazy-tags.md): Lazy `dlopen` `libcurl` HTTP/2 reactor (zero dyld/Keychain overhead, 2.8 MB binary, 3.8 MiB local RSS), non-blocking event-driven prefetch + `files.pythonhosted.org` pre-dial, parallel intra-wheel unpacking from RAM, and lazy 600-tag env probe -> **8/8 warm sweep over `uv`** (`list` **4.6 ms**, `requests` **12.0 ms / 6.32x**, `trio` **med 64.5 ms / 2.18x**, `trio+pyc` **519.5 ms / 1.12x**, `resolve` **12.7 ms / 1.62x**), **cold `requests` 0.96 s vs `uv` 1.32 s (1.38x faster, 3/3 rounds!)**, and **cold `trio` 29p 3.21 s mean vs `uv` 3.67 s mean (3.52 s vs 3.49 s median, 3.9x vs `pip`)**.
- [Iter 12 — Native Cross-Platform Cloner (`clonefile` / `FICLONE` / `copy_file_range` + `futimens`)](iter-12-native-clone-and-copy-file-range.md): Unified C tree cloner (`native/bpip_clone.c`) with APFS `clonefile(2)` + C-speed namespace merge on macOS, `FICLONE` CoW reflink + `copy_file_range(2)` on Linux, and nanosecond `futimens` preservation (`requests` **11.1 ms / 7.30x vs `uv`**).
- [Iter 13 — Cached Pre-Compiled `.pyc` Bytecode Trees](iter-13-cached-pyc-bytecode.md): Pre-compile `root-pyc-<cache_tag>-<magic>/` once per `(wheel, python_magic)` and clone `.py` + `__pycache__/*.pyc` together in 1 syscall with preserved mtimes -> default `install trio` with bytecode (966 `.pyc` files) drops **519–770 ms → 100.9 ms (med 99.7 ms, 17.4 MiB RSS)** — **6.96x faster than `uv --compile-bytecode`** and **43.8x faster than `pip 26.1.2`**!
