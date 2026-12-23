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

Measured with `hyperfine 2.0.0` on macOS arm64 (Python 3.14.6, identical venvs, isolated caches, `--no-compile` for apples-to-apples parity with `uv` defaults) using [Astral's `uv` benchmark workloads](https://github.com/astral-sh/uv/blob/main/BENCHMARKS.md):

| Benchmark | `pip 26.1.2` | `uv 0.14.0` | `bpip` (Blood) | `bpip` vs `pip` |
|---|---:|---:|---:|---:|
| `list` (30 pkgs) | 273.2 ms *(39.1 MiB)* | 15.9 ms *(17.5 MiB)* | **9.2 ms** *(5.9 MiB)* | **29.6x faster** |
| `freeze` (30 pkgs) | 240.9 ms *(41.3 MiB)* | 13.5 ms *(17.4 MiB)* | **9.3 ms** *(5.8 MiB)* | **26.0x faster** |
| `check` (30 pkgs) | 238.5 ms *(41.7 MiB)* | 15.4 ms *(18.4 MiB)* | **10.0 ms** *(5.9 MiB)* | **23.8x faster** |
| Warm install: `requests` (5 pkgs, fresh venv) | 810.3 ms *(70.8 MiB)* | 80.1 ms clone / 116.1 ms copy | **59.2 ms** *(med 46.7 ms)* | **13.7x faster** |
| Warm install: `black` (7 pkgs, fresh venv) | 857.0 ms *(68.2 MiB)* | 85.8 ms clone / 148.8 ms copy | **66.9 ms** *(med 62.9 ms)* | **12.8x faster** |
| Warm install: `trio.lock.txt` (29 pkgs, fresh venv) | 2,488.3 ms *(72.5 MiB)* | 163.9 ms clone / 1,158.0 ms copy | **710.0 ms** *(med 682.0 ms)* | **3.5x faster** |
| Warm resolution: `trio.in` (29 pkgs) | 990.0 ms *(73.6 MiB)* | 24.3 ms *(29.8 MiB)* | **54.4 ms** *(med 50.1 ms)* | **18.2x faster** |

Reproduce locally:

```sh
./bench/run_benchmarks.sh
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
- Warm wheel installs unpack `.whl` archives sequentially rather than using a pre-unpacked APFS `clonefile()` / hardlink cache.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Please follow our [Code of Conduct](CODE_OF_CONDUCT.md) and report security vulnerabilities privately as described in [SECURITY.md](SECURITY.md).

## License

MIT — see [LICENSE](LICENSE).
