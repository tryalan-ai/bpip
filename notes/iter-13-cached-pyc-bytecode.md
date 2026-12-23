# Iter 13 — Cached Pre-Compiled `.pyc` Bytecode Trees (`root-pyc-<cache_tag>-<magic>`)

## Diagnosis
Default `pip install` (and `uv pip install --compile-bytecode`) compiles every installed `.py` file to PEP 3147 `.pyc` bytecode. On `trio.lock.txt` (29 packages, 966 `.py` files), spawning CPython to recompile all 966 identical files on every install dominated total runtime:
- macOS: `bpip` **519–770 ms**, `uv --compile-bytecode` **581–703 ms**, `pip` **3,640–4,418 ms**.
- Linux x86_64: `bpip` **1,516 ms**, `uv` **1,476 ms**, `pip` **5,156 ms**.

## Changes Made
1. **Python Bytecode Tag in Env Probe (`env.blood`, bumped `PROBE_CACHE_VERSION` → `v2`)**:
   - Captures `pyc_tag = "<sys.implementation.cache_tag>-<importlib.util.MAGIC_NUMBER.hex()>"` (e.g. `cpython-314-2b0e0d0a`) inside the cached base-interpreter probe (0.00 ms warm cost).
2. **Atomic Pre-Compiled Bytecode Trees (`wheel.blood` + `commands_install.blood`)**:
   - `warm_pyc_caches` clones each cached wheel's `root/` into a private staging tree via `bpip_clone_or_merge_tree` (1 APFS `clonefile(2)` syscall on macOS / `FICLONE` + `copy_file_range` + `futimens` on Linux), compiles all `.py` files across missing wheels in parallel batches using CPython's frozen `importlib._bootstrap_external._code_to_timestamp_pyc` with clean package-relative `dfile` paths and `sys.pycache_prefix = None`, marks `.pyc_ok`, and atomically renames into `<cache>/unpacked-v3/<key>/root-pyc-<pyc_tag>/`.
   - On every warm install without `--no-compile` (and when `SOURCE_DATE_EPOCH` is unset), `install_from_cached_meta` clones `root-pyc-<pyc_tag>/<top>` in **1 syscall per package**, cloning both `.py` and `__pycache__/*.pyc` with identical nanosecond mtimes — **zero Python subprocesses spawned!**
   - Respects `SOURCE_DATE_EPOCH` (falls back to `compileall` for PEP 552 hash-based `.pyc`) and falls back gracefully on unwritable caches.
3. **Regression Test (`install_tests.blood`)**: Added `test "cached bytecode pre-compiles once and clones pyc files with intact cache"` (48/48 passing).

## Benchmark Results (`hyperfine 2.0.0`, Apple M1 Pro, APFS, Python 3.14.6)

| Benchmark | `pip 26.1.2` | `uv 0.14.0` | **`bpip` (Iter 13)** | vs `pip` | vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| Install `trio.lock.txt` with bytecode (29p, 966 `.pyc`) | 4,417.7 ms *(med 4,391.1)* | 702.7 ms *(med 700.9)* | **100.9 ms** *(med 99.7)* | **43.8x faster** | **6.96x faster** | **17.4 MiB** |

- Verified all **966 `.pyc` files** present and imported by Python 3.14.6 with **zero recompilation** (`st_mtime_ns` unchanged after importing `sphinx`, `babel`, `jinja2`, `pygments`, `requests`, `attrs`, `outcome`, `sniffio`, `sortedcontainers`, `docutils`).
- Peak RSS fell from **43.2 MiB → 17.4 MiB**!
