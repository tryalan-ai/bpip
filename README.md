# bpip

**A drop-in `pip` implementation written in [Blood](https://github.com/anomalyco/blood).**

`bpip` compiles to a single **~2.8 MB native binary** (linking only `libSystem` on macOS, lazy-loading system `libcurl` via `dlopen` on first network request) with zero Python runtime startup overhead for environment inspection, dependency resolution, and wheel installation, while targeting full CLI and output compatibility with `pip 26.x`.

> [!WARNING]
> `bpip` is experimental and built on pre-alpha Blood (`v0.0.19`). Network TLS uses the system's audited `libcurl` / OS trust store (loaded lazily via `dlopen`).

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

Measured with `hyperfine 2.0.0` on macOS arm64 (Apple M1 Pro, APFS, Python 3.14.6, identical venvs, isolated caches, `--no-compile` for apples-to-apples parity with `uv` defaults unless noted) using [Astral's `uv` benchmark workloads](https://github.com/astral-sh/uv/blob/main/BENCHMARKS.md). See [notes/hill-climb.md](notes/hill-climb.md) for the full 11-iteration optimization log.

### Warm cache (**8/8 faster than `uv` and `pip`**)

| Benchmark | `pip 26.1.2` | `uv 0.14.0` | `bpip` (Blood) | `bpip` vs `pip` | `bpip` vs `uv` | `bpip` RSS |
|---|---:|---:|---:|---:|---:|---:|
| `list` (30 pkgs) | 184.1 ms | 12.4 ms | **4.6 ms** *(med 4.5)* | **39.8x faster** | **2.69x faster** | 3.8 MiB |
| `freeze` (30 pkgs) | 206.3 ms | 12.7 ms | **4.8 ms** *(med 4.6)* | **43.4x faster** | **2.67x faster** | 3.9 MiB |
| `check` (30 pkgs) | 218.4 ms | 13.9 ms | **4.7 ms** *(med 4.5)* | **46.3x faster** | **2.95x faster** | 3.8 MiB |
| Warm install: `requests` (5 pkgs, fresh venv) | 636.8 ms | 75.5 ms | **12.0 ms** *(med 10.6)* | **53.2x faster** | **6.32x faster** | 7.5 MiB |
| Warm install: `black` (7 pkgs, fresh venv) | 658.4 ms | 75.1 ms | **12.3 ms** *(med 12.5)* | **53.6x faster** | **6.11x faster** | 8.2 MiB |
| Warm install: `trio.lock.txt` (29 pkgs, fresh venv) | 1,668.0 ms | 159.2 ms | **73.1 ms** *(med 64.5)* | **22.8x faster** | **2.18x faster** | 17.6 MiB |
| Warm install: `trio.lock.txt` + bytecode (29 pkgs) | 3,640.9 ms | 581.2 ms | **519.5 ms** *(med 512.4)* | **7.0x faster** | **1.12x faster** | 43.2 MiB |
| Warm resolution: `trio.in` (29 pkgs) | 763.5 ms | 20.5 ms | **12.7 ms** *(med 12.7)* | **60.1x faster** | **1.62x faster** | 15.8 MiB |

### Cold install (empty cache + fresh venv, interleaved rounds)

| Workload | `pip 26.1.2` | `uv 0.14.0` | `bpip` (Blood) | `bpip` vs `pip` | `bpip` vs `uv` |
|---|---:|---:|---:|---:|---:|
| Cold install: `requests` (5 pkgs, 3 rounds) | 2.49 s *(2.36–3.08)* | 1.32 s *(0.94–1.33)* | **0.96 s** *(0.82–1.17)* | **2.59x faster** | **1.38x faster** |
| Cold install: `trio.lock.txt` (29 pkgs, 5 rounds) | 13.71 s *(10.40–14.00)* | 3.49 s *(mean 3.67, 2.42–5.29)* | **3.52 s** *(mean 3.21, 2.55–3.69)* | **3.9x faster** | **1.14x mean / parity median** |

Apple M1 Pro over Wi-Fi, Python 3.14.6, tools interleaved so network drift hits all three equally. Cold results depend heavily on network RTT and packet loss; see [notes/iter-11-libcurl-async-pipeline-and-lazy-tags.md](notes/iter-11-libcurl-async-pipeline-and-lazy-tags.md) and [notes/benchmarks-2026-12-23.md](notes/benchmarks-2026-12-23.md) for full round-by-round details.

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
├── commands_install.blood   # install, download, wheel
├── commands_uninstall.blood # uninstall
├── commands_inspect.blood   # list, freeze, show, check, inspect, debug, index
├── commands_util.blood      # hash, cache, lock, completion, search
├── core_tests.blood         # Unit tests for PEP 503 / 440 / 508 / 425
├── install_tests.blood      # Install, cache safety & index regression tests
└── bench/                   # Reproducible warm (bench_table.py) & cold (cold_install.sh) benchmarks
```

## Known Limitations

- Isolated PEP 517 build environments (auto-provisioning `[build-system].requires` into a temporary venv for sdists without pre-installed build tools) are not yet implemented; wheels install without Python build tools.
- VCS (`git+https://...`) cloning is not yet implemented.
- On macOS APFS, warm installs use single-syscall `clonefile(2)` directory cloning from the unpacked wheel cache; Linux falls back to parallel file copies (reflink/`FICLONE` support can be added similarly).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Please follow our [Code of Conduct](CODE_OF_CONDUCT.md) and report security vulnerabilities privately as described in [SECURITY.md](SECURITY.md).

## License

MIT — see [LICENSE](LICENSE).
