# Iter 14 — Zero-DOM `std.json.Cursor` Filter, Pre-Sorted `simple-env-v3` & Zero-Clone Greedy Solver

## Diagnosis
1. **Warm resolution (`resolve trio.in`, 29p) was 12.7 ms on macOS and 13.1–14.4 ms on Linux**:
   - `simple-env-v2` stored ~80–150 historical versions per package in ascending (oldest-first) order. On every warm resolve, `bpip` parsed ~2,500 lines (`parse_version` × 2,500), Shell-sorted all 2,500 candidates, and called `clone_search_state` 29 times (`O(N²)` ~435 deep `Choice` clones) because `single_cand_only` only triggered on pinned lockfiles.
2. **Cold PyPI JSON parsing (`charset-normalizer` 2 MB, `markupsafe` 1.5 MB)**:
   - `parse_simple_json` built a full `std.json.Value` DOM tree for every JSON object across all 29 Simple API pages (~8 MB JSON, ~4,000+ historical platform wheels) and parsed `url`, `hashes`, and `requires-python` for all of them before discarding ~98% on PEP 425 wheel tag filtering.

## Changes Made
1. **Zero-DOM Streaming `parse_simple_json_for_env` (`index.blood`)**:
   - Uses Blood's `std.json.Cursor` directly over raw `[u8]` response bytes with zero DOM allocations.
   - Reads `"filename"` first and checks PEP 425 `wheel_rank_in_map` immediately — rejecting ~98% of incompatible platform/Python wheels before touching `url`, `hashes`, `requires-python`, `yanked`, or `core-metadata`.
2. **Pre-Sorted `simple-env-v3` + O(1) Top-Match Scanner (`index.blood`, `commands_util.blood`)**:
   - Sorts candidates best-first (non-yanked, version descending, wheel before sdist, lowest tag rank) before writing `simple-env-v3/<key>.tsv`.
   - `try_read_best_env_candidate` scans from line 0 (newest non-yanked wheel first) and returns on the very first compatible row — parsing ~1 line per package (~29 `parse_version` calls total instead of ~2,500!).
   - `filter_and_rank_candidates` checks `already_sorted` before running Shell sort.
3. **Zero-Clone Greedy Fast Path (`solve_greedy_fast` in `resolver.blood`)**:
   - Resolves conflict-free warm dependency graphs in place with **zero `SearchState` clones** and **zero Shell sorts**, reading ~1 line from `simple-env-v3` + 200-byte `meta-v1` per package.
   - On any cache miss or version conflict, seamlessly falls back to the full `warm_resolution_caches` + backtracking `solve_backtrack` solver with identical semantics.

## Benchmark Results (Apple M1 Pro, APFS, Python 3.14.6, `pip 26.1.2`, `uv 0.14.0`)

### Warm Cache (`hyperfine 2.0.0`, byte-for-byte parity verified — **8/8 clean sweep over `uv` and `pip`**)

| Benchmark | `pip 26.1.2` | `uv 0.14.0` | **`bpip` (Iter 14)** | vs `pip` | vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `list` (30p) | 178.4 ms | 10.9 ms | **4.3 ms** *(med 4.2)* | **41.5x** | **2.53x** | **3.8 MiB** |
| `freeze` (30p) | 201.1 ms | 10.9 ms | **4.7 ms** *(med 4.7)* | **42.8x** | **2.31x** | **3.8 MiB** |
| `check` (30p) | 209.0 ms | 12.8 ms | **4.6 ms** *(med 4.5)* | **45.8x** | **2.80x** | **3.9 MiB** |
| Install `requests` (5p) | 616.4 ms | 72.2 ms | **7.3 ms** *(med 7.2)* | **84.1x** | **9.85x** | **5.4 MiB** |
| Install `black` (7p) | 631.2 ms | 78.2 ms | **9.8 ms** *(med 9.9)* | **64.2x** | **7.96x** | **5.8 MiB** |
| Install `trio.lock.txt` (29p) | 1,605.0 ms | 151.0 ms | **67.9 ms** *(med 63.8)* | **23.6x** | **2.22x** | **7.1 MiB** |
| Install `trio.lock.txt` + bytecode (29p, 966 `.pyc`) | 3,484.3 ms | 533.8 ms | **91.5 ms** *(med 90.0)* | **38.1x** | **5.83x** | **7.1 MiB** |
| Resolve `trio.in` (29p) | 750.6 ms | 21.7 ms | **6.0 ms** *(med 5.9)* | **124.9x** | **3.61x** | **4.5 MiB** |

### Cold Cache (empty cache + fresh venv every run, interleaved rounds — **8/8 individual rounds won vs `uv`!**)

**Cold `requests` (5 packages, 3 interleaved rounds):**
| Tool | R1 | R2 | R3 | Median | Range | vs `uv` |
|---|---:|---:|---:|---:|---:|---:|
| `uv 0.14.0` | 1.93 s | 1.71 s | 1.71 s | 1.71 s | 1.71–1.93 s | 1.00x |
| **`bpip` (Iter 14)** | **0.99 s** | **0.88 s** | **0.90 s** | **0.90 s** | **0.88–0.99 s** | **1.90x faster** *(3/3)* |

**Cold `trio.lock.txt` (29 packages, 5 interleaved rounds):**
| Tool | R1 | R2 | R3 | R4 | R5 | Mean | Median | Range | vs `uv` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `uv 0.14.0` | 3.55 s | 5.54 s | 2.89 s | 2.84 s | 2.82 s | 3.53 s | 2.89 s | 2.82–5.54 s | 1.00x |
| **`bpip` (Iter 14)** | **3.45 s** | **2.29 s** | **2.65 s** | **1.82 s** | **2.12 s** | **2.47 s** | **2.29 s** | **1.82–3.45 s** | **1.26x med / 1.43x mean** *(5/5)* |

- **10/10 clean sweep over `uv 0.14.0` and `pip 26.1.2`** across all 8 warm workloads and both cold workloads!
- Verified `blood check`, `blood test` (48/48 passed), `blood lint` (0 warnings), real Python imports, and `pip check`.
