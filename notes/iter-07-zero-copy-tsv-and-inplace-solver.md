# Iter 7 — Zero-Copy TSV Index Scan, Zero-Clone Pinned Solver & Smart Thread-Pool Threshold

**Date:** 2026-12-23  
**Hypothesis:**
1. `read_env_index_cache` (`simple-env-v2`) allocated a `Vec<str>` via `.split("\t")` for every candidate row (~1,500 rows across `trio.in`). Scanning tab offsets directly on `text` eliminates ~1,500 Vec allocations and ~13,500 intermediate string slices.
2. When installing locked requirements (`trio.lock.txt`, 29 pinned `==` versions), `solve_backtrack` cloned the entire `SearchState` (`Map<str, ReqConstraint>`, `Map<str, Choice>`, `Vec<str>`) 29 times in an O(N^2) cascade even though each pinned package had only 1 candidate and zero backtracking branches.
3. For tiny installs (`<8` wheels like `requests` and `black`), waking `par_map` just to read 5–7 tiny 150-byte `meta.tsv` files added thread-pool synchronization overhead (`black` jumped from 13.0 ms to 20.2 ms in Iter 6).

## Changes
- `index.blood`: Replaced `lv.to_owned().split("\t")` in `read_env_index_cache` with a zero-copy 9-column tab scanner (`next_tab_span`) and inline integer parsing for `cached_tag_rank`.
- `resolver.blood`: Added `assign_in_place_and_solve` for single-candidate (`ranked_cands.len() == 1`) packages so pinned lockfiles resolve with zero `SearchState` clones.
- `commands_install.blood`: Raised parallel `load_cached_wheel_meta` threshold from `>= 2` to `>= 8` wheels so small installs avoid extra thread-pool wakeups while keeping parallel work-stealing `clonefile` for all multi-wheel installs.

## Final 3-Way Results (`pip 26.1.2` vs `uv 0.14.0` vs `bpip`, `hyperfine 2.0.0`)

| Benchmark | `pip 26.1.2` | `uv 0.14.0` | `bpip` (Blood) | `bpip` vs `pip` | `bpip` vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `list` (30p) | 188.0 ms | 12.4 ms | **5.5 ms** *(med 4.6)* | **34.0x** | **2.25x** | 4.3 MiB |
| `freeze` (30p) | 212.8 ms | 12.7 ms | **4.9 ms** *(med 4.8)* | **43.5x** | **2.58x** | 4.3 MiB |
| `check` (30p) | 216.1 ms | 13.3 ms | **4.5 ms** *(med 4.4)* | **47.6x** | **2.93x** | 4.3 MiB |
| `install requests` (5p) | 726.8 ms | 76.7 ms | **10.8 ms** *(med 10.7)* | **67.1x** | **7.09x** | 8.5 MiB |
| `install black` (7p) | 692.5 ms | 79.1 ms | **14.9 ms** *(med 12.8)* | **46.4x** | **5.30x** | 9.1 MiB |
| `install trio` (29p) | 1,683.8 ms | 155.6 ms | **71.7 ms** *(med 71.1)* | **23.5x** | **2.17x** | 18.3 MiB |
| `resolve trio.in` (29p) | 860.0 ms | 19.9 ms | **13.2 ms** *(med 13.2)* | **65.2x** | **1.51x** | 16.6 MiB |

### Total Hill-Climb Gain (Iter 0 -> Iter 7)
- `list` (30p): `9.2 ms -> 5.5 ms` *(med 4.6 ms)* (**1.7x–2.0x faster**)
- `freeze` (30p): `9.3 ms -> 4.9 ms` (**1.9x faster**)
- `check` (30p): `10.0 ms -> 4.5 ms` (**2.2x faster**)
- `install requests` (5p): `59.2 ms -> 10.8 ms` (**5.5x faster**, **7.09x faster than `uv`**, **67.1x faster than `pip`**)
- `install black` (7p): `66.9 ms -> 14.9 ms` *(med 12.8 ms)* (**4.5x–5.2x faster**, **5.30x faster than `uv`**)
- `install trio` (29p): `710.0 ms -> 71.7 ms` (**9.9x faster**, **2.17x faster than `uv`**, **23.5x faster than `pip`**)
- `resolve trio.in` (29p): `54.4 ms -> 13.2 ms` (**4.1x faster**, **1.51x faster than `uv`**, **65.2x faster than `pip`**)
