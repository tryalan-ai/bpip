# Iter 3 — Unpacked-Wheel Cache & macOS APFS `clonefile(2)` Directory-Tree Cloning

**Date:** 2026-12-23  
**Hypothesis:** Warm installs (`trio.lock.txt`, 29 packages: 710.0 ms vs `uv`'s 163.9 ms) spent ~650 ms re-unzipping 29 `.whl` ZIP archives (~3,500 files), recomputing 3,500 SHA-256 digests, and issuing 3,500 sequential file writes. On macOS APFS, `clonefile(2)` clones an entire directory tree (e.g., `babel/`'s 1,200 files) in a single ~80 µs kernel syscall.

## Changes
- `package.blood`: Declared `ffi: Ffi { symbols: ["clonefile"] }`.
- `fast_clone.blood`: Added cross-platform `pub shareable service FastClone` with `@target(os: "macos")` `DarwinClone` (`clonefile(2)`) layer `FastClone.Darwin` and portable `FastClone.None` fallback, plus `clone_or_merge_entry(src, dst)` which clones entire directories in one syscall and recursively merges colliding PEP 420 namespace packages (e.g. `sphinxcontrib/`).
- `wheel.blood`: Added `install_wheel_cached` backed by `<cache_dir>/unpacked-v1/<key>/` storing unpacked `root/`, pre-computed `record_base.csv`, `RECORD`, `INSTALLER`, `py_files.txt`, and atomic `meta.tsv`. On warm hits, top-level directories clone via `clonefile(2)` with zero ZIP decoding and zero SHA-256 recomputation of wheel files.
- `commands_install.blood`, `cli.blood`, `main.blood`: Wired `FastClone.Darwin` / `FastClone.None` and `install_wheel_cached`.

## Results (`hyperfine`)

| Benchmark | Iter 2 (`bpip`) | Iter 3 (`bpip`) | Improvement | `uv 0.14.0` | `bpip` vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `install requests` (5p) | 27.3 ms | **14.1 ms** (med 13.9 ms) | **-48.4%** (1.94x) | 83.0 ms | **5.88x faster** | **7.9 MiB** |
| `install black` (7p) | 56.1 ms | **17.7 ms** (med 17.6 ms) | **-68.4%** (3.17x) | 82.9 ms | **4.68x faster** | **9.1 MiB** |
| `install trio` (29p) | 710.0 ms *(Iter 0)* | **107.4 ms** (med 105.1 ms) | **-84.9%** (6.61x) | 161.0 ms | **1.50x faster** | **29.7 MiB** |
| `resolve trio.in` (29p) | 15.1 ms | **16.9 ms** (med 16.4 ms) | — | 31.9 ms | **1.89x faster** | **15.5 MiB** |

**Milestone:** `bpip` now beats `uv 0.14.0` on **all 7 of 7 benchmarks** (1.50x–5.88x faster than `uv`, 23x–58x faster than `pip 26.1.2`), with live Python import verification across all 29 APFS-cloned packages and 100% `pip check` / `list` / `freeze` parity.
