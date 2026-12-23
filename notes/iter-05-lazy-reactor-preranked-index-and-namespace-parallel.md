# Iter 5 — Lazy HTTP Reactor, Pre-Ranked `simple-env-v2` Cache & Full-Parallel Namespace Cloning

**Date:** 2026-12-23  
**Hypothesis:** Even on 100% warm-cache runs (`install requests`, `install black`, `install trio`, `resolve trio.in`), three avoidable costs remained:
1. `main.blood` unconditionally started `http.Client.Reactor` (background event-loop thread + kqueue poller) for every `install`/`resolve`, even when zero network requests are made.
2. `read_env_index_cache` (`simple-env-v1`) re-parsed every wheel filename with `parse_wheel_filename` and re-queried `env.tag_ranks` on every run (~3–5 ms across 29 packages).
3. All 7 `sphinxcontrib-*` packages share the `sphinxcontrib/` PEP 420 namespace directory, so Iter 4 fell back to installing them sequentially in Phase 2.

## Changes
- `main.blood` & `http_client.blood`: Removed eager `http.Client.Reactor` startup from `main.blood`; native HTTP requests now spin up `http.ClientFetch` lazily only on actual cache misses.
- `index.blood` & `resolver.blood`: Upgraded index cache to `simple-env-v2`, storing each wheel's pre-computed `cached_tag_rank` and `cached_build_tag` in the TSV so `filter_and_rank_candidates` does O(1) ranking without calling `parse_wheel_filename` or `wheel_rank_in_map`.
- `commands_install.blood`, `wheel.blood`, `fast_clone.blood`: Pre-create shared namespace top-level directories (e.g. `sphinxcontrib/`) once on the main thread before fanning out, allowing all 29 cached wheels (including all 7 `sphinxcontrib-*` packages) to clone concurrently in `std.tasks.par_map`.

## Results (Full 7-Benchmark Suite, `hyperfine` vs `uv 0.14.0`)

| Benchmark | Iter 4 (`bpip`) | Iter 5 (`bpip`) | Improvement | `uv 0.14.0` | `bpip` vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `list` (30p) | 5.8 ms | **5.0 ms** (med 4.9 ms) | **-13.8%** | 12.4 ms | **2.51x faster** | **4.2 MiB** |
| `freeze` (30p) | 5.7 ms | **5.4 ms** (med 5.3 ms) | **-5.3%** | 13.0 ms | **2.39x faster** | **4.2 MiB** |
| `check` (30p) | 5.2 ms | **5.0 ms** (med 5.0 ms) | **-3.8%** | 23.0 ms *(med 15.5)* | **4.55x faster** *(3.1x med)* | **4.3 MiB** |
| `install requests` (5p) | 12.5 ms | **13.1 ms** (med **11.5 ms**) | — | 76.8 ms | **5.87x faster** *(6.5x med)* | **8.5 MiB** |
| `install black` (7p) | 15.5 ms | **13.0 ms** (med **12.8 ms**) | **-16.1%** | 78.4 ms | **6.04x faster** | **9.2 MiB** |
| `install trio` (29p) | 74.6 ms | **78.2 ms** (med **72.9 ms**) | — | 165.0 ms | **2.11x faster** | **18.3 MiB** |
| `resolve trio.in` (29p) | 18.0 ms | **13.8 ms** (med **13.8 ms**) | **-23.3%** | 22.6 ms | **1.63x faster** | **16.6 MiB** |
