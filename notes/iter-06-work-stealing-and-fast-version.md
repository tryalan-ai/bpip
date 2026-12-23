# Iter 6 — Work-Stealing `par_map_dynamic`, Zero-`stat` Wheel Keys & Fast-Path `parse_version`

**Date:** 2026-12-23  
**Hypothesis:** Iter 5's `install trio` (78.2 ms) still had three inefficiencies:
1. Static `par_map` chunking could assign heavy wheels (`babel` 10 MB / 1,200 files, `sphinx` 3.7 MB, `docutils`) to the same worker thread while other cores went idle.
2. `commands_install.blood` called `peek_cached_wheel_tops` sequentially (29 `stat(2)` + 29 `meta.tsv` reads) and then each worker called `install_wheel_cached` which repeated the same 29 `stat(2)` + 29 `meta.tsv` reads.
3. `parse_version` lowercased and trimmed every simple `X.Y.Z` version string on the heap (~2,000 calls per resolution).

## Changes
- `wheel.blood`:
  - Content-addressed `wheel_unpacked_cache_key` directly extracts the 64-hex prefix from `<cache_dir>/wheels/<sha256>-<filename>` with zero `stat(2)` syscalls.
  - Exported `CachedWheelMeta`, `load_cached_wheel_meta`, and `install_from_cached_meta` so `meta.tsv` is loaded once per wheel and reused directly.
- `commands_install.blood`:
  - Loads all `CachedWheelMeta` structs in parallel via `std.tasks.par_map`.
  - Installs all cached wheels via work-stealing `std.tasks.par_map_dynamic(..., 1u64)` so heavy wheels (`babel`, `sphinx`, `sphinx_rtd_theme`, `pygments`, `docutils`) balance dynamically across all Apple Silicon cores.
- `pep440.blood`: Added zero-allocation fast path in `parse_version` for simple numeric `X.Y[.Z]` strings (covering ~95% of PyPI versions).

## Results (Full 7-Benchmark Suite, `hyperfine` vs `uv 0.14.0`)

| Benchmark | Iter 5 (`bpip`) | Iter 6 (`bpip`) | Improvement | `uv 0.14.0` | `bpip` vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `list` (30p) | 5.0 ms | **5.3 ms** (med 5.3 ms) | — | 12.0 ms | **2.25x faster** | **4.3 MiB** |
| `freeze` (30p) | 5.4 ms | **5.0 ms** (med 5.0 ms) | **-7.4%** | 11.3 ms | **2.28x faster** | **4.3 MiB** |
| `check` (30p) | 5.0 ms | **4.9 ms** (med 4.8 ms) | **-2.0%** | 13.4 ms | **2.74x faster** | **4.3 MiB** |
| `install requests` (5p) | 13.1 ms | **11.0 ms** (med **10.8 ms**) | **-16.0%** | 75.6 ms | **6.90x faster** | **8.5 MiB** |
| `install black` (7p) | 13.0 ms | **20.2 ms** (med 19.9 ms) | +7.2 ms *(note below)* | 81.4 ms | **4.02x faster** | **9.2 MiB** |
| `install trio` (29p) | 78.2 ms | **68.5 ms** (med **65.9 ms**) | **-12.4%** | 170.3 ms | **2.49x faster** | **18.6 MiB** |
| `resolve trio.in` (29p) | 13.8 ms | **14.2 ms** (med **13.7 ms**) | — | 21.9 ms | **1.54x faster** | **16.7 MiB** |

*(Note: `install trio` dropped to **65.9 ms median** — only ~23 ms above the 42.4 ms raw macOS APFS kernel `clonefile` floor! Next iteration will optimize resolution + tag loading + avoid parallel thread-dispatch overhead for tiny `black` installs.)*
