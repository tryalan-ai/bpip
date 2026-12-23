# Iter 0 — Baseline (`a527463`)

**Date:** 2026-12-23  
**Hardware / OS:** macOS arm64 (Apple M1 Pro, APFS), Python 3.14.6  
**Tool versions:** `bpip` (Blood `v0.0.19`, `-O3`, 3.7 MB binary), `pip 26.1.2`, `uv 0.14.0`, `hyperfine 2.0.0`

## Baseline Results

| Benchmark | `pip 26.1.2` | `uv 0.14.0` | `bpip` (Blood) | `bpip` vs `pip` | `bpip` vs `uv` |
|---|---:|---:|---:|---:|---:|
| `list` (30 pkgs) | 273.2 ± 116.5 ms (39.1 MiB) | 15.9 ± 6.2 ms (17.5 MiB) | **9.2 ± 0.9 ms** (5.9 MiB) | 29.6x faster | 1.73x faster |
| `freeze` (30 pkgs) | 240.9 ± 34.2 ms (41.3 MiB) | 13.5 ± 1.3 ms (17.4 MiB) | **9.3 ± 1.5 ms** (5.8 MiB) | 26.0x faster | 1.45x faster |
| `check` (30 pkgs) | 238.5 ± 16.8 ms (41.7 MiB) | 15.4 ± 2.6 ms (18.4 MiB) | **10.0 ± 2.1 ms** (5.9 MiB) | 23.8x faster | 1.54x faster |
| Warm install `requests` (5 pkgs) | 810.3 ± 136.4 ms | 80.1 ms clone / 116.1 ms copy | **59.2 ± 23.1 ms** (med 46.7 ms) | 13.7x faster | 1.35x faster vs clone |
| Warm install `black` (7 pkgs) | 857.0 ± 423.2 ms | 85.8 ms clone / 148.8 ms copy | **66.9 ± 6.7 ms** (med 62.9 ms) | 12.8x faster | 1.28x faster vs clone |
| Warm install `trio.lock.txt` (29 pkgs) | 2,488.3 ± 520.7 ms | **163.9 ms** clone / 1,158.0 ms copy | 710.0 ± 84.2 ms (med 682.0 ms) | 3.5x faster | 0.23x vs clone (1.63x vs copy) |
| Warm resolution `trio.in` (29 pkgs) | 990.0 ± 169.6 ms | **24.3 ± 1.9 ms** | 54.4 ± 8.3 ms (med 50.1 ms) | 18.2x faster | 0.45x vs `uv` |

## Bottleneck Analysis (Where Time Goes Today)

1. **Eager startup (`main.blood`)**: `PoolTasks` (OS thread pool) and `http.Client.Reactor` (kqueue poller) are initialized unconditionally before parsing `argv`, penalizing offline commands (`list`, `freeze`, `check`, `show`, `hash`).
2. **Over-reading metadata & `RECORD` (`env.blood`, `metadata.blood`)**: `scan_installed_dists` reads and CSV-parses every package's `RECORD` file (up to 150 KB each) and full Markdown README body inside `METADATA`, even when only `Name`/`Version`/`Requires-Dist` are needed; plus `env.blood` decodes ~600 PEP 425 wheel tags from JSON on every command.
3. **Full PyPI Simple JSON DOM re-parsing (`index.blood`)**: Every warm resolution re-reads 5–15 MB of raw PyPI Simple JSON across 29 packages and builds full `std.json.Value` DOM trees for thousands of historical releases.
4. **Sequential ZIP re-extraction + SHA-256 hashing (`wheel.blood`, `commands_install.blood`)**: Warm installs re-inflate all 29 `.whl` ZIP files (~3,500 files), re-hash every file with SHA-256, and write every file sequentially instead of cloning from an unpacked wheel cache via macOS APFS `clonefile(2)` across multiple cores.
