# Iter 1 — Lazy Runtime Startup & Fast Dist Scanning

**Date:** 2026-12-23  
**Hypothesis:** Offline inspection commands (`list`, `freeze`, `check`, `show`) were paying ~4–5 ms of avoidable overhead because:
1. `main.blood` unconditionally initialized `std.tasks.PoolTasks` (OS thread pool) and `http.Client.Reactor` (kqueue poller) before parsing `argv`.
2. `scan_installed_dists` eagerly read and CSV-parsed every package's `RECORD` file (up to 150 KB each), `INSTALLER`, `REQUESTED`, and full Markdown README bodies inside `METADATA`.
3. `detect_python_env` parsed ~600 PEP 425 wheel tags and built a 600-entry `tag_ranks` map even for commands that never inspect wheel tags.

## Changes
- `main.blood` & `cli.blood`: Split `run_cli_local` vs `run_cli` via `cli_needs_network_runtime`; local commands now run directly under `std.sys.Host` with zero thread pool or HTTP reactor startup.
- `metadata.blood`: Added `parse_metadata_headers_only(text)` stopping at the first blank line and skipping README description copies.
- `env.blood`: Added `detect_python_env_opts(override, load_tags)` and `scan_installed_dists_opts(..., DistScanOpts)` to skip `RECORD`, `INSTALLER`, `REQUESTED`, `direct_url.json`, and wheel tag parsing when unused.
- `commands_inspect.blood` & `commands_install.blood`: Added `cmd_list_local` and wired minimal `DistScanOpts` per command.

## Results (30-package `trio` virtualenv, `hyperfine --warmup 3 --runs 15`)

| Benchmark | Iter 0 (`bpip`) | Iter 1 (`bpip`) | Improvement | `uv 0.14.0` | `bpip` vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `list` (30p) | 9.2 ms (5.9 MiB) | **5.1 ms** (med 5.0 ms) | **-44.6%** (1.80x) | 12.5 ms | **2.44x faster** | **4.1 MiB** |
| `freeze` (30p) | 9.3 ms (5.8 MiB) | **5.2 ms** (med 5.1 ms) | **-44.1%** (1.79x) | 13.0 ms | **2.51x faster** | **4.1 MiB** |
| `check` (30p) | 10.0 ms (5.9 MiB) | **5.2 ms** (med 5.2 ms) | **-48.0%** (1.92x) | 15.7 ms | **3.04x faster** | **4.2 MiB** |

Parity: `list`, `freeze`, `check` verified 100% byte-for-byte identical to `pip 26.1.2`.
