# bpip

**A drop-in `pip` implementation written in [Blood](https://github.com/anomalyco/blood).**

`bpip` compiles to a single **~3.7 MB native binary** with zero Python runtime startup overhead for environment inspection, dependency resolution, and wheel installation, while targeting full CLI and output compatibility with `pip 26.x`.

> [!WARNING]
> `bpip` is experimental and built on pre-alpha Blood (`v0.0.19`). Blood's upstream `pkg/tls` and cryptography are marked unaudited — do not rely on them for security-critical production workloads yet.

## Features

- **All 18 `pip` subcommands**: `install`, `download`, `uninstall`, `freeze`, `inspect`, `list`, `show`, `check`, `config`, `search`, `cache`, `index`, `wheel`, `hash`, `completion`, `debug`, `lock`, and `help`.
- **Full Python packaging standards in pure Blood**:
  - **PEP 440**: Version parsing, canonicalization, ordering (epochs, pre/post/dev, local segments), and specifiers (`==`, `!=`, `<=`, `>=`, `<`, `>`, `~=`, `===`, wildcards).
  - **PEP 503 & PEP 691**: Package name normalization, Simple Repository HTML & JSON (`application/vnd.pypi.simple.v1+json`) clients, and `--find-links`.
  - **PEP 508**: Requirement specifiers, extras, direct URLs, and full boolean environment marker evaluation.
  - **PEP 425 / PEP 427 / PEP 376**: Wheel tag ranking, pure-Blood ZIP wheel extraction, `.data/` scheme mapping, `#!python` shebang rewriting, `console_scripts`/`gui_scripts` launcher generation, and SHA-256 `RECORD`/`INSTALLER`/`REQUESTED` writing.
  - **PEP 517 / PEP 660**: Source distribution (`.tar.gz`/`.zip`/local dir) & editable wheel building via `pyproject.toml`.
  - **PEP 592 / PEP 610 / PEP 658 / PEP 668 / PEP 751**: Yanked release filtering, `direct_url.json`, fast `.metadata` fetching without full wheel download, externally-managed environment checks, and `pylock.toml` lockfile generation.
- **Byte-for-byte parity**: Verified with `diff -u` against `pip 26.1.2` for `list` (`columns`, `freeze`, `json`), `freeze`, `check`, `show`, `hash`, and `uninstall`.

## Quick Start

### Prerequisites

- [Blood `v0.0.19`](https://github.com/anomalyco/blood) (`curl -fsSLO https://github.com/anomalyco/blood/raw/HEAD/tools/install/install.sh && sh install.sh`)
- Clang 16+ (macOS 15+ arm64 or Linux x86-64-v3 / arm64)

### Build & Test

```sh
git clone https://github.com/tryalan-ai/bpip.git
cd bpip

blood check
blood test
blood build bpip.main -o ./bpip
```

### Usage

Use `bpip` anywhere you use `pip`:

```sh
./bpip --version
./bpip install requests
./bpip list
./bpip freeze
./bpip show requests
./bpip check
./bpip lock -o pylock.toml requests
./bpip uninstall -y requests
```

Target any Python interpreter or virtual environment with `--python`:

```sh
./bpip --python .venv/bin/python install -r requirements.txt
```

## Benchmarks (`bpip` vs `pip 26.1.2` vs `uv 0.14.0`)

Measured with `hyperfine 2.0.0` on macOS arm64 (Apple M1 Pro, APFS, Python 3.14.6, identical venvs, isolated caches, `--no-compile` for apples-to-apples parity with `uv` defaults) using [Astral's `uv` benchmark workloads](https://github.com/astral-sh/uv/blob/main/BENCHMARKS.md). See [notes/hill-climb.md](notes/hill-climb.md) for the full 7-iteration optimization log.

| Benchmark | `pip 26.1.2` | `uv 0.14.0` | `bpip` (Blood) | `bpip` vs `pip` | `bpip` vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `list` (30 pkgs) | 188.0 ms | 12.4 ms | **5.5 ms** *(med 4.6)* | **34.0x faster** | **2.25x faster** | 4.3 MiB |
| `freeze` (30 pkgs) | 212.8 ms | 12.7 ms | **4.9 ms** *(med 4.8)* | **43.5x faster** | **2.58x faster** | 4.3 MiB |
| `check` (30 pkgs) | 216.1 ms | 13.3 ms | **4.5 ms** *(med 4.4)* | **47.6x faster** | **2.93x faster** | 4.3 MiB |
| Warm install: `requests` (5 pkgs, fresh venv) | 726.8 ms | 76.7 ms | **10.8 ms** *(med 10.7)* | **67.1x faster** | **7.09x faster** | 8.5 MiB |
| Warm install: `black` (7 pkgs, fresh venv) | 692.5 ms | 79.1 ms | **14.9 ms** *(med 12.8)* | **46.4x faster** | **5.30x faster** | 9.1 MiB |
| Warm install: `trio.lock.txt` (29 pkgs, fresh venv) | 1,683.8 ms | 155.6 ms | **71.7 ms** *(med 71.1)* | **23.5x faster** | **2.17x faster** | 18.3 MiB |
| Warm resolution: `trio.in` (29 pkgs) | 860.0 ms | 19.9 ms | **13.2 ms** *(med 13.2)* | **65.2x faster** | **1.51x faster** | 16.6 MiB |

### Cold install

The table above has every package already cached. With an empty cache, `uv` is still faster:

| Cold install: `trio.lock.txt` (29 pkgs) | Median of 9 | Range |
|---|---:|---:|
| `uv 0.14.0` | **1.45 s** | 1.25–14.81 s |
| `bpip` | 1.86 s | 1.57–12.76 s |
| `pip 26.1.2` | 8.83 s | 8.26–10.49 s |

Apple M1 Pro over Wi-Fi, Python 3.14.3, tools interleaved. One round stalled for `uv` and another for `bpip`, hence the long ranges. `bpip` is 4.7x faster than `pip` and 1.3x slower than `uv` here. Cold results depend heavily on the network, so measure on your own. The latest full run is in [notes/benchmarks-2026-12-23.md](notes/benchmarks-2026-12-23.md).

On GitHub's Linux runners the gap is about 1.1x: `uv` 0.48 s, `bpip` 0.51 s, `pip` 3.46 s on x86_64. Cached installs there are 1.4x to 8.8x faster than `uv`; resolving and installs with bytecode are level or slightly behind. [Linux tables](notes/benchmarks-2026-12-23.md#linux).

Reproduce locally:

```sh
./bench/run_benchmarks.sh
./bench/cold_install.sh bench/trio.lock.txt
```

## Project Layout

```text
├── package.blood            # Blood package manifest (deps: zip, tar, toml, http)
├── package.lock             # Pinned dependency lockfile
├── main.blood               # Binary entry point & host layer wiring
├── cli.blood                # Global CLI parser, PIP_* env vars, command router
├── config.blood             # pip.conf / pip.ini reader, writer & `pip config`
├── pep503.blood             # PEP 503 normalization, hashing, base64url, URL utils
├── pep440.blood             # PEP 440 versions & specifier sets
├── pep508.blood             # PEP 508 requirements & environment markers
├── pep425.blood             # PEP 425 / 427 wheel & sdist tags + ranking
├── metadata.blood           # METADATA, WHEEL, entry_points.txt, RECORD, direct_url.json
├── requirements.blood       # requirements.txt & constraints.txt parser
├── env.blood                # Python env probe (pyvenv.cfg fast path) & site-packages scanner
├── http_client.blood        # Pooled Blood HTTP client, disk cache, curl fallback
├── index.blood              # PEP 691 JSON + PEP 503 HTML Simple API & find-links
├── resolver.blood           # Backtracking dependency resolver
├── wheel.blood              # Pure-Blood wheel installer & script generator
├── sdist.blood              # PEP 517 / 660 sdist extraction & wheel builder
├── commands_install.blood   # install, download, wheel
├── commands_uninstall.blood # uninstall
├── commands_inspect.blood   # list, freeze, show, check, inspect, debug, index
├── commands_util.blood      # hash, cache, lock, completion, search
├── core_tests.blood         # Unit tests for PEP 503 / 440 / 508 / 425
└── bench/run_benchmarks.sh  # Reproducible hyperfine benchmark script
```

## Known Limitations

- Isolated PEP 517 build environments (auto-provisioning `[build-system].requires` into a temporary venv for sdists without pre-installed build tools) are not yet implemented; wheels install without Python build tools.
- VCS (`git+https://...`) cloning is not yet implemented.
- On macOS APFS, warm installs use single-syscall `clonefile(2)` directory cloning from the unpacked wheel cache; Linux falls back to parallel file copies (reflink/`FICLONE` support can be added similarly).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Please follow our [Code of Conduct](CODE_OF_CONDUCT.md) and report security vulnerabilities privately as described in [SECURITY.md](SECURITY.md).

## License

MIT — see [LICENSE](LICENSE).
