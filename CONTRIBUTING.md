# Contributing to bpip

Thanks for your interest in contributing to `bpip`!

## Development Setup

1. Install [Blood `v0.0.19`](https://github.com/anomalyco/blood):
   ```sh
   curl -fsSLO https://github.com/anomalyco/blood/raw/HEAD/tools/install/install.sh
   sh install.sh
   export PATH="$HOME/.blood/bin:$PATH"
   ```
2. Clone and verify the repository:
   ```sh
   git clone https://github.com/tryalan-ai/bpip.git
   cd bpip
   blood check
   blood test
   blood build bpip.main -o ./bpip
   ```

## Inner Loop & Verification Gate

- During development: run `blood test` after edits.
- Before opening a pull request, run the full gate:
  ```sh
  blood check
  blood test
  blood lint
  blood build bpip.main -o ./bpip
  ./scripts/pip_parity.sh
  ```
- For any CLI compatibility or output change, diff `./bpip` output directly against `pip` on the same Python environment (`diff -u <(python3 -m pip ...) <(./bpip ...)`). `scripts/pip_parity.sh` runs that comparison for `list`, `freeze`, `check`, `show`, `hash`, and `uninstall` using locally built wheels (pip 26.x required; no PyPI access during the checks).
- Never commit secrets, tokens, `.blood/` store files, compiled binaries (`/bpip`), or local test caches.

## Compatibility Philosophy

`bpip` treats upstream `pip` as the behavioral oracle. When adding flags, fixing edge cases, or optimizing hot paths, preserve `pip`'s exit codes, output formatting, and PEP semantics.
