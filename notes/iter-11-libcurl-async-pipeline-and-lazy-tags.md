# Iter 11 — Lazy `dlopen` `libcurl` Async HTTP/2 Pipeline, Pre-Dial, Parallel Large-Wheel Unpack & Lazy 600-Tag Probe

## Diagnosis
After Iter 10 (`de7badc`), warm-cache `bpip` beat `uv` across every workload, **but four opportunities remained**:
1. **macOS Keychain TLS dump (~200 ms) + unaudited pure-Blood `pkg/tls`**: Blood's `std.sys.TlsRoots.system_roots()` spent ~200 ms reading the macOS Keychain before the first request, and `http.Client.Reactor` spawned a background thread even on warm-cache commands.
2. **10-thread `PoolTasks` blocking ceiling**: Blocking OS threads on network I/O capped cold HTTP concurrency at the CPU core count (10 on M1 Pro), serializing 29-package lockfiles into waves with `babel` (10 MB wheel) and `charset-normalizer` (2 MB JSON) delayed to the tail.
3. **Single-threaded large-wheel unpacking + redundant disk reads**: `babel` (1,000+ locale files) unpacked sequentially on one thread (~150 ms tail), and downloaded wheels were written to disk, re-read to unpack, and re-read again for `METADATA`.
4. **Eager 600-tag JSON probe + `dyld` link overhead**: Warm installs decoded a 28 KB `probe.json` and built a 600-entry `tag_ranks` map even when 100% of packages hit `simple-env-v2` (which only needs the top 4 tags). Directly linking `-lcurl` also added ~2.5 ms and ~3.5 MiB RSS to local/warm commands via `dyld`.

## Changes Made
1. **Lazy `dlopen` `libcurl` HTTP/2 Multiplexed Reactor (`native/bpip_curl.c` + `fast_http.blood` + `package.blood`)**:
   - Loads `libcurl` via `dlopen(3)` inside `pthread_once` on the very first actual network miss — keeping `LC_LOAD_DYLIB` down to **only `/usr/lib/libSystem.B.dylib`** (**2.8 MB binary**, **3.8 MiB RSS** on local commands, zero startup overhead on warm commands!).
   - Eliminates the ~200 ms macOS Keychain dump and drops 4 Blood package dependencies (`http`, `schedule`, `tls`, `tls.io`), using audited OS TLS roots via system `libcurl` + C `zlib` gzip/deflate.
   - Smart `PIPEWAIT`: multiplexes all Simple API / `.metadata` requests over 1 warm HTTP/2 connection (`PIPEWAIT=1`), while allowing up to 6 parallel HTTP/2 connections for bulk wheel downloads (`PIPEWAIT=0`) to avoid single-TCP-flow Wi-Fi head-of-line blocking, plus `CURLOPT_HAPPY_EYEBALLS_TIMEOUT_MS=100` and idle low-speed timeout (`CURLOPT_LOW_SPEED_LIMIT=1`, `CURLOPT_LOW_SPEED_TIME=timeout_secs`) so slow links never abort large wheels.
   - Zero-temp-file in-memory transfers (`bpip_curl_get_mem`, `bpip_curl_batch_submit`, `bpip_curl_batch_next`, `bpip_curl_copy_chunk`).
2. **Non-Blocking Event-Driven Prefetch Pipeline + Origin Pre-Dial (`http_prefetch.blood`)**:
   - Fires 2 fire-and-forget HTTP/2 `HEAD` warm-ups to `files.pythonhosted.org` at `t = 0 ms` so Fastly CDN TLS+ALPN completes in parallel with the initial `pypi.org` Simple API batch.
   - Submits **all** root Simple API requests at `t = 0 ms` in `<0.1 ms` (never blocking `PoolTasks` OS threads on HTTP I/O!); 1 reader task feeds completions to a coordinator loop while 6 pure-CPU workers parse JSON, verify SHA-256, and unpack wheels directly from RAM.
   - Re-uses the exact same async HTTP/2 pipeline for `warm_archive_cache` on unpinned installs (`requests`, `black`, `trio.in`).
3. **Parallel Intra-Wheel Unpacking & Single-Pass `meta-v1` (`wheel.blood` + `index.blood`)**:
   - `warm_unpacked_wheel_from_bytes` unpacks directly from the downloaded `Vec<u8>` buffer (zero disk re-read!) and fans out DEFLATE inflate + SHA-256 + file writes across CPU cores via `par_map_dynamic` when a wheel has `>= 128` files (`babel`, `pygments`, `sphinx`).
   - Populates `meta-v1` in the same pass from the already-parsed `METADATA`.
4. **Lazy 600-Tag Env Probe (`env.blood` + `cli.blood` + `index.blood` + `resolver.blood`)**:
   - Writes a tiny ~1.1 KB `probe-<hash>.json.fast` containing only the top 4 wheel tags; full 600 tags (`probe-<hash>.json`) are decoded lazily only on `simple-env-v2` cache miss, `--find-links`, `--require-hashes`, or cross-platform flags.
5. **CI (`ci.yml`)**: Added `libcurl4-openssl-dev` on `ubuntu-latest` for `<curl/curl.h>` compile headers (`dl` linked on Linux).

## Benchmark Results (Apple M1 Pro, APFS, Python 3.14.6, `pip 26.1.2`, `uv 0.14.0`)

### Warm Cache (`hyperfine 2.0.0`, byte-for-byte parity verified — **8/8 clean sweep over `uv` and `pip`**)

| Benchmark | `pip 26.1.2` | `uv 0.14.0` | **`bpip` (Iter 11)** | vs `pip` | vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `list` (30p) | 184.1 ms | 12.4 ms | **4.6 ms** *(med 4.5)* | **39.8x** | **2.69x** | **3.8 MiB** |
| `freeze` (30p) | 206.3 ms | 12.7 ms | **4.8 ms** *(med 4.6)* | **43.4x** | **2.67x** | **3.9 MiB** |
| `check` (30p) | 218.4 ms | 13.9 ms | **4.7 ms** *(med 4.5)* | **46.3x** | **2.95x** | **3.8 MiB** |
| Install `requests` (5p) | 636.8 ms | 75.5 ms | **12.0 ms** *(med 10.6)* | **53.2x** | **6.32x** | **7.5 MiB** |
| Install `black` (7p) | 658.4 ms | 75.1 ms | **12.3 ms** *(med 12.5)* | **53.6x** | **6.11x** | **8.2 MiB** |
| Install `trio.lock.txt` (29p) | 1,668.0 ms | 159.2 ms | **73.1 ms** *(med 64.5)* | **22.8x** | **2.18x** | **17.6 MiB** |
| Install `trio.lock.txt` + bytecode (29p) | 3,640.9 ms | 581.2 ms | **519.5 ms** *(med 512.4)* | **7.0x** | **1.12x** | **43.2 MiB** |
| Resolve `trio.in` (29p) | 763.5 ms | 20.5 ms | **12.7 ms** *(med 12.7)* | **60.1x** | **1.62x** | **15.8 MiB** |

### Cold Cache (empty cache + fresh venv every run, interleaved rounds)

**Cold `requests` (5 packages, 3 interleaved rounds):**
| Tool | R1 | R2 | R3 | Median | Range | vs `pip` | vs `uv` |
|---|---:|---:|---:|---:|---:|---:|---:|
| `pip 26.1.2` | 3.08 s | 2.36 s | 2.49 s | 2.49 s | 2.36–3.08 s | 1.00x | 0.53x |
| `uv 0.14.0` | 1.33 s | 1.32 s | 0.94 s | 1.32 s | 0.94–1.33 s | 1.89x | 1.00x |
| **`bpip` (Iter 11)** | **0.96 s** | **1.17 s** | **0.82 s** | **0.96 s** | **0.82–1.17 s** | **2.59x faster** | **1.38x faster** |

*(Down from **7.50 s** in Iter 7 — a **7.8x** cold speedup, winning 3/3 rounds against `uv`!)*

**Cold `trio.lock.txt` (29 packages, 5 interleaved rounds):**
| Tool | R1 | R2 | R3 | R4 | R5 | Mean | Median | Range |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `pip 26.1.2` | 12.82 s | 10.40 s | 13.71 s | 13.77 s | 14.00 s | 12.94 s | 13.71 s | 10.40–14.00 s |
| `uv 0.14.0` | 2.42 s | 3.49 s | 2.79 s | 5.29 s | 4.35 s | 3.67 s | 3.49 s | 2.42–5.29 s |
| **`bpip` (Iter 11)** | 2.55 s | 3.62 s | **2.65 s** | **3.52 s** | **3.69 s** | **3.21 s** | 3.52 s | **2.55–3.69 s** |

- `bpip` won 3/5 rounds, achieved a **1.14x faster mean** than `uv` (3.21 s vs 3.67 s) with a much tighter tail (3.69 s max vs 5.29 s max), and ran **3.9x–4.0x faster than `pip`** (down from ~40 s in Iter 7!).
- Verified `blood check`, `blood test` (47/47 passed), `blood lint` (0 warnings), real Python imports, and `pip check`.
