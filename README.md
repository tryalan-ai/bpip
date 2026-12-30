# bpip

[![BloodPkg](https://bloodpkg.org/badge/tryalan-ai/bpip.svg)](https://bloodpkg.org/pkg/tryalan-ai/bpip/)

**A drop-in `pip` implementation written in [Blood](https://github.com/anomalyco/blood).**

`bpip` compiles to a single **~2.8 MB native binary** (linking only `libSystem` on macOS, lazy-loading system `libcurl` via `dlopen` on first network request) with zero Python runtime startup overhead for environment inspection, dependency resolution, and wheel installation, while targeting full CLI and output compatibility with `pip 26.x`.

> [!WARNING]
> `bpip` is experimental and built on pre-alpha Blood. Network TLS uses the system's audited `libcurl` / OS trust store (loaded lazily via `dlopen`).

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

- [Blood](https://github.com/anomalyco/blood), pinned in [`package.blood`](package.blood) and installed by the steps below
- Clang 16+ (macOS 15+ arm64 or Linux x86-64-v3 / arm64)

### Prebuilt binaries

GitHub Releases publish `bpip-<tag>-linux-x86_64.tar.gz`, `bpip-<tag>-linux-aarch64.tar.gz`, and `bpip-<tag>-macos-arm64.tar.gz`, plus `SHA256SUMS.txt`. After downloading a matching tarball:

```sh
# Linux
sha256sum -c --ignore-missing SHA256SUMS.txt
# macOS
grep ' bpip-<tag>-macos-arm64.tar.gz$' SHA256SUMS.txt | shasum -a 256 -c
tar xzf bpip-<tag>-linux-x86_64.tar.gz
./bpip --version
```

Use the `linux-aarch64` archive on Linux ARM64 hosts and the `macos-arm64` archive on Apple Silicon. Each tarball contains `bpip`, `LICENSE`, and `README.md`.

### Build & Test

```sh
git clone https://github.com/tryalan-ai/bpip.git
cd bpip
bash scripts/install-blood.sh
export PATH="${BLOOD_HOME:-$HOME/.blood}/bin:$PATH"

blood pkg fetch
blood check
blood test
blood build bpip.main -o ./bpip
./scripts/pip_parity.sh
```

`scripts/pip_parity.sh` diffs `./bpip` against pip 26.x for `list`, `freeze`, `check`, `show`, `hash`, and `uninstall`.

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

Measured with `hyperfine 2.0.0` on macOS arm64 (Apple M1 Pro, APFS, Python 3.14.6, identical venvs, isolated caches, `--no-compile` for apples-to-apples parity with `uv` defaults unless noted) using [Astral's `uv` benchmark workloads](https://github.com/astral-sh/uv/blob/main/BENCHMARKS.md). See [notes/hill-climb.md](notes/hill-climb.md) for the full 14-iteration optimization log.

### Warm cache (**8/8 faster than `uv` and `pip`**)

| Benchmark | `pip 26.1.2` | `uv 0.14.0` | `bpip` (Blood) | `bpip` vs `pip` | `bpip` vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `list` (30 pkgs) | 178.4 ms | 10.9 ms | **4.3 ms** *(med 4.2)* | **41.5x faster** | **2.53x faster** | 3.8 MiB |
| `freeze` (30 pkgs) | 201.1 ms | 10.9 ms | **4.7 ms** *(med 4.7)* | **42.8x faster** | **2.31x faster** | 3.8 MiB |
| `check` (30 pkgs) | 209.0 ms | 12.8 ms | **4.6 ms** *(med 4.5)* | **45.8x faster** | **2.80x faster** | 3.9 MiB |
| Warm install: `requests` (5 pkgs, fresh venv) | 616.4 ms | 72.2 ms | **7.3 ms** *(med 7.2)* | **84.1x faster** | **9.85x faster** | 5.4 MiB |
| Warm install: `black` (7 pkgs, fresh venv) | 631.2 ms | 78.2 ms | **9.8 ms** *(med 9.9)* | **64.2x faster** | **7.96x faster** | 5.8 MiB |
| Warm install: `trio.lock.txt` (29 pkgs, fresh venv) | 1,605.0 ms | 151.0 ms | **67.9 ms** *(med 63.8)* | **23.6x faster** | **2.22x faster** | 7.1 MiB |
| Warm install: `trio.lock.txt` + bytecode (29 pkgs) | 3,484.3 ms | 533.8 ms | **91.5 ms** *(med 90.0)* | **38.1x faster** | **5.83x faster** | 7.1 MiB |
| Warm resolution: `trio.in` (29 pkgs) | 750.6 ms | 21.7 ms | **6.0 ms** *(med 5.9)* | **124.9x faster** | **3.61x faster** | 4.5 MiB |

### Cold install (empty cache + fresh venv, interleaved rounds — **2/2 faster than `uv` and `pip`**)

| Workload | `uv 0.14.0` | `bpip` (Blood) | `bpip` vs `uv` |
|---|---:|---:|---:|
| Cold install: `requests` (5 pkgs, 3 rounds) | 1.71 s *(1.71–1.93)* | **0.90 s** *(0.88–0.99)* | **1.90x faster** *(3/3 rounds)* |
| Cold install: `trio.lock.txt` (29 pkgs, 5 rounds) | 2.89 s *(mean 3.53, 2.82–5.54)* | **2.29 s** *(mean 2.47, 1.82–3.45)* | **1.26x med / 1.43x mean** *(5/5 rounds)* |

Apple M1 Pro over Wi-Fi, Python 3.14.6, tools interleaved so network drift hits all tools equally. Cold results depend heavily on network RTT and packet loss; see [notes/iter-14-cursor-json-presorted-cache-and-greedy-solver.md](notes/iter-14-cursor-json-presorted-cache-and-greedy-solver.md) and [notes/benchmarks-2026-12-23.md](notes/benchmarks-2026-12-23.md) for full macOS and Linux x86_64/arm64 details.

On GitHub's Linux runners `uv` leads first installs of the 29 packages: 0.53 s to `bpip`'s 0.60 s on x86_64, 0.42 s to 0.61 s on arm64. Cached installs there are 1.2x to 9.1x faster than `uv`; resolving and installs with bytecode are 2–5% behind. [Linux tables](notes/benchmarks-2026-12-23.md#linux).

Reproduce locally:

```sh
./bench/run_benchmarks.sh
./bench/cold_install.sh bench/trio.lock.txt
```

## Project Layout

```text
├── package.blood            # Blood package manifest (deps: zip, tar, toml; FFI: clonefile + lazy libcurl)
├── package.lock             # Pinned dependency lockfile
├── native/bpip_clone.c      # Native macOS clonefile + Linux FICLONE/copy_file_range + futimens
├── native/bpip_curl.c       # Lazy dlopen libcurl HTTP/2 multiplexed reactor
├── fast_http.blood          # FastHttp service & libcurl FFI bindings
├── fast_clone.blood         # APFS clonefile(2) copy-on-write FFI bindings
├── main.blood               # Binary entry point & host layer wiring
├── cli.blood                # Global CLI parser, PIP_* env vars, command router
├── config.blood             # pip.conf / pip.ini reader, writer & `pip config`
├── pep503.blood             # PEP 503 normalization, hashing, base64url, URL utils
├── pep440.blood             # PEP 440 versions & specifier sets
├── pep508.blood             # PEP 508 requirements & environment markers
├── pep425.blood             # PEP 425 / 427 wheel & sdist tags + ranking
├── metadata.blood           # METADATA, WHEEL, entry_points.txt, RECORD, direct_url.json
├── requirements.blood       # requirements.txt & constraints.txt parser
├── env.blood                # Python env probe (pyvenv.cfg + lazy 600-tag fast path) & site-packages scanner
├── http_client.blood        # HTTP/2 client, disk cache, hash verification
├── http_prefetch.blood      # Non-blocking event-driven HTTP/2 prefetch pipeline + pre-dial
├── index.blood              # PEP 691 JSON + PEP 503 HTML Simple API & find-links
├── resolver.blood           # Backtracking dependency resolver
├── wheel.blood              # Pure-Blood wheel installer, parallel unpack & APFS clonefile cache
├── sdist.blood              # PEP 517 / 660 sdist extraction & wheel builder
├── build_isolation.blood    # Isolated PEP 517 build venv provisioning
├── commands_install.blood   # install, download, wheel
├── commands_uninstall.blood # uninstall
├── commands_inspect.blood   # list, freeze, show, check, inspect, debug, index
├── commands_util.blood      # hash, cache, lock, completion, search
├── core_tests.blood         # Unit tests for PEP 503 / 440 / 508 / 425
├── install_tests.blood      # Install, cache safety & index regression tests
├── build_isolation_tests.blood # Offline isolated PEP 517 build tests
└── bench/                   # Reproducible warm (bench_table.py) & cold (cold_install.sh) benchmarks
```

## Known Limitations

- VCS (`git+https://...`) cloning is not yet implemented.
- Private index authentication (`.netrc` / embedded credentials) and installing from PEP 751 `pylock.toml` lockfiles are not yet implemented (`bpip lock` already writes `pylock.toml`).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Please follow our [Code of Conduct](CODE_OF_CONDUCT.md) and report security vulnerabilities privately as described in [SECURITY.md](SECURITY.md).

## License

MIT — see [LICENSE](LICENSE).
