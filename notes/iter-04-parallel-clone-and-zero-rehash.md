# Iter 4 — Multi-Core Parallel APFS Cloning, Zero-Rehash Cache Hits & `O_APPEND` RECORD

**Date:** 2026-12-23  
**Hypothesis:** Iter 3's `install trio` (107.4 ms vs `uv` 161.0 ms) had three remaining hot spots:
1. `commands_install.blood` passed `cand.hashes` into `download_to_cache`, causing `download_to_cache` to re-read and SHA-256 hash all 29 cached `.whl` archives (~20 MB total) on every warm install.
2. `install_wheel_cached` re-read `record_base.csv` (up to 150 KB per wheel) and rewrote the entire `RECORD` file for every package with `REQUESTED` or scripts.
3. All 29 wheels installed sequentially on 1 CPU core, and root index reads in `resolver.blood` ran sequentially.

## Changes
- `http_client.blood`: Added `download_to_cache_fast(url, index_hashes, required_hashes, opts)` — verifies `index_hashes` on network download before writing to cache, and on warm cache hits returns immediately in O(1) without re-hashing unless the user explicitly supplied `--hash=` (`required_hashes`).
- `wheel.blood`: Upgraded unpacked cache to `unpacked-v2` storing base `RECORD` directly inside `dist-info/RECORD` and finishing it with a single `O_APPEND` write (`append_file_checked`), eliminating `record_base.csv` reads/rewrites; added `peek_cached_wheel_tops`.
- `commands_install.blood`: Added two-phase lock-free parallel wheel installation using `std.tasks.par_map` — Phase 1 installs all wheels with disjoint cached top-level directories across all CPU cores simultaneously; Phase 2 installs colliding namespace packages (`sphinxcontrib/*`) sequentially.
- `index.blood` & `resolver.blood`: Added shareable `try_read_env_index_cache` and parallel pre-fetch of root package index caches via `std.tasks.par_map`.

## Results (Full 7-Benchmark Suite, `hyperfine` vs `uv 0.14.0`)

| Benchmark | Iter 3 (`bpip`) | Iter 4 (`bpip`) | Improvement | `uv 0.14.0` | `bpip` vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `list` (30p) | 5.1 ms | **5.8 ms** (med 5.7 ms) | — | 14.0 ms | **2.42x faster** | **4.1 MiB** |
| `freeze` (30p) | 5.2 ms | **5.7 ms** (med 5.5 ms) | — | 14.9 ms | **2.62x faster** | **4.1 MiB** |
| `check` (30p) | 5.2 ms | **5.2 ms** (med 5.2 ms) | — | 15.6 ms | **2.99x faster** | **4.1 MiB** |
| `install requests` (5p) | 14.1 ms | **12.5 ms** (med 11.9 ms) | **-11.3%** | 94.3 ms | **7.56x faster** | **8.5 MiB** |
| `install black` (7p) | 17.7 ms | **15.5 ms** (med 15.4 ms) | **-12.4%** | 84.8 ms | **5.48x faster** | **9.4 MiB** |
| `install trio` (29p) | 107.4 ms | **74.6 ms** (med 73.6 ms) | **-30.5%** (1.44x) | 194.7 ms | **2.61x faster** | **18.7 MiB** |
| `resolve trio.in` (29p) | 16.9 ms | **18.0 ms** (med 17.2 ms) | — | 23.4 ms | **1.30x faster** | **17.0 MiB** |

Peak RSS on `install trio` dropped from **60.6 MiB -> 29.7 MiB -> 18.7 MiB** (vs `uv` 39.4 MiB, `pip` 72.5 MiB).
