# Iter 2 — Compact Env-Scoped Simple Index & Header-Only Metadata Caches

**Date:** 2026-12-23  
**Hypothesis:** Warm dependency resolution (`trio.in`, 29 packages: 54.4 ms vs `uv`'s 24.3 ms) spent ~40 ms re-reading 5–15 MB of raw PyPI Simple JSON from `http-v2` and allocating full `std.json.Value` DOM trees for thousands of incompatible-platform historical releases, plus re-parsing full 50 KB README bodies inside `METADATA`.

## Changes
- `http_client.blood`: Exported `write_bytes_fast` (zero-fsync `OpenHow.Truncate` + `write_all`).
- `index.blood`:
  - Added `fetch_package_candidates_for_env`: filters raw Simple API candidates by `Requires-Python` and `env.tag_ranks`, retains the winning wheel + sdist per version, and caches the result in `<cache_dir>/simple-env-v1/<hash>.tsv` (~2 KB instead of 500 KB–2 MB JSON; bypassed when `--require-hashes`, `--find-links`, `--no-index`, or `--no-cache-dir` is active).
  - Added compact dependency-only `<cache_dir>/meta-v1/<hash>.txt` cache (~200 bytes storing only `Name`, `Version`, `Requires-Python`, `Provides-Extra`, `Requires-Dist`) parsed via `parse_metadata_headers_only` (both for PEP 658 `.metadata` and wheel-extracted `METADATA`).
- `resolver.blood`: Switched `get_candidates_cached` to call `fetch_package_candidates_for_env`.

## Results (`hyperfine`)

| Benchmark | Iter 0 (`bpip`) | Iter 2 (`bpip`) | Improvement | `uv 0.14.0` | `bpip` vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `resolve trio.in` (29p) | 54.4 ms (44.5 MiB) | **15.1 ms** (med 15.2 ms) | **-72.2%** (3.60x) | 23.9 ms | **1.59x faster** | **15.7 MiB** |
| `install requests` (5p) | 59.2 ms (32.9 MiB) | **27.3 ms** (med 27.4 ms) | **-53.9%** (2.17x) | 77.4 ms | **2.84x faster** | **8.7 MiB** |
| `install black` (7p) | 66.9 ms (23.4 MiB) | **56.1 ms** (med 55.6 ms) | **-16.1%** (1.19x) | 79.2 ms | **1.41x faster** | **18.2 MiB** |

`bpip` now beats `uv 0.14.0` on **6 of 7** benchmarks (`list`, `freeze`, `check`, `resolve trio.in`, `install requests`, `install black`). Next target: crush the final benchmark (`install trio` 29 pkgs) with an unpacked-wheel cache + macOS APFS `clonefile(2)`.
