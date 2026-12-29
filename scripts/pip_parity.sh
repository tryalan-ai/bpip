#!/usr/bin/env bash
# Byte-for-byte CLI parity against upstream pip 26.x.
# Generates local PEP 427 wheels, installs them with pip into fresh venvs,
# and diffs stdout + exit codes for the commands README.md claims match pip.
#
# usage: scripts/pip_parity.sh
# env:
#   BPIP            path to the bpip binary (default: <repo>/bpip)
#   PYTHON          host interpreter used to create venvs (default: python3)
#   PIP_FIND_LINKS  optional directory of local wheels (e.g. pip 26.x) for offline bootstrap
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
BPIP="${BPIP:-$ROOT_DIR/bpip}"
HOST_PYTHON="${PYTHON:-python3}"

if [ ! -x "$BPIP" ]; then
  echo "error: bpip binary not found or not executable: $BPIP" >&2
  echo "build it with: blood build bpip.main -o ./bpip" >&2
  exit 1
fi

if ! command -v "$HOST_PYTHON" >/dev/null 2>&1 && [ ! -x "$HOST_PYTHON" ]; then
  echo "error: host Python not found: $HOST_PYTHON" >&2
  exit 1
fi

if ! "$HOST_PYTHON" -m pip --version >/dev/null 2>&1; then
  echo "error: $HOST_PYTHON has no pip; install pip 26.x first" >&2
  exit 1
fi

HOST_PIP_VERSION="$("$HOST_PYTHON" -m pip --version | awk '{print $2}')"
case "$HOST_PIP_VERSION" in
  26.*) ;;
  *)
    echo "error: parity suite requires pip 26.x, found pip $HOST_PIP_VERSION ($HOST_PYTHON)" >&2
    exit 1
    ;;
esac

WORK="$(mktemp -d "${TMPDIR:-/tmp}/bpip-parity.XXXXXX")"
cleanup() {
  rm -rf "$WORK"
}
trap cleanup EXIT

export PIP_DISABLE_PIP_VERSION_CHECK=1
export PIP_NO_COLOR=1
export PIP_NO_INPUT=1
export NO_COLOR=1
export COLUMNS=80
unset PIP_REQUIRE_VIRTUALENV || true

PASSED=0
FAILED=0

pass() {
  PASSED=$((PASSED + 1))
  printf 'ok  %s\n' "$1"
}

fail() {
  FAILED=$((FAILED + 1))
  printf 'FAIL  %s\n' "$1" >&2
}

venv_python() {
  printf '%s/bin/python\n' "$1"
}

bootstrap_venv() {
  local dest="$1"
  "$HOST_PYTHON" -m venv "$dest"
  local py
  py="$(venv_python "$dest")"
  local got
  got="$("$py" -m pip --version | awk '{print $2}')"
  if [ "$got" != "$HOST_PIP_VERSION" ]; then
    if [ -n "${PIP_FIND_LINKS:-}" ]; then
      "$HOST_PYTHON" -m pip --python "$py" install -q --disable-pip-version-check \
        --no-index --find-links "$PIP_FIND_LINKS" "pip==$HOST_PIP_VERSION"
    else
      "$HOST_PYTHON" -m pip --python "$py" install -q --disable-pip-version-check \
        "pip==$HOST_PIP_VERSION"
    fi
  fi
}

install_wheels() {
  local py="$1"
  shift
  "$py" -m pip install -q --disable-pip-version-check --no-index --no-deps --no-compile "$@"
}

# Compare stdout and exit code of `python -m pip` vs `bpip --python`.
assert_parity() {
  local label="$1"
  local py="$2"
  shift 2

  local pip_out="$WORK/out.pip"
  local bpip_out="$WORK/out.bpip"
  local pip_err="$WORK/err.pip"
  local bpip_err="$WORK/err.bpip"
  local pip_ec=0
  local bpip_ec=0

  set +e
  "$py" -m pip --disable-pip-version-check --no-color --no-input "$@" >"$pip_out" 2>"$pip_err"
  pip_ec=$?
  "$BPIP" --python "$py" --no-color --no-input "$@" >"$bpip_out" 2>"$bpip_err"
  bpip_ec=$?
  set -e

  local ok=1
  if [ "$pip_ec" -ne "$bpip_ec" ]; then
    ok=0
    printf 'exit code mismatch for %s: pip=%s bpip=%s\n' "$label" "$pip_ec" "$bpip_ec" >&2
  fi
  if ! diff -u "$pip_out" "$bpip_out"; then
    ok=0
    printf 'stdout mismatch for %s\n' "$label" >&2
  fi

  if [ "$ok" -eq 1 ]; then
    pass "$label (exit $pip_ec)"
  else
    fail "$label"
    if [ -s "$pip_err" ] || [ -s "$bpip_err" ]; then
      echo "----- pip stderr -----" >&2
      cat "$pip_err" >&2
      echo "----- bpip stderr -----" >&2
      cat "$bpip_err" >&2
    fi
  fi
}

echo "bpip pip parity"
echo "  pip:    $HOST_PIP_VERSION ($HOST_PYTHON)"
echo "  bpip:   $BPIP"
echo "  python: $("$HOST_PYTHON" -c 'import sys; print(sys.version.split()[0])')"
echo

# ---------------------------------------------------------------------------
# Local PEP 427 fixtures (no PyPI).
# ---------------------------------------------------------------------------
WHEEL_DIR="$WORK/wheels"
mkdir -p "$WHEEL_DIR"

"$HOST_PYTHON" - "$WHEEL_DIR" <<'PY'
import base64
import hashlib
import sys
import zipfile
from pathlib import Path

wheel_dir = Path(sys.argv[1])


def record_hash(data: bytes) -> str:
    digest = hashlib.sha256(data).digest()
    return "sha256=" + base64.urlsafe_b64encode(digest).decode().rstrip("=")


def write_wheel(name: str, version: str, requires=None, summary="parity fixture") -> None:
    dist = name.replace("-", "_")
    files = {
        f"{dist}/__init__.py": f'__version__ = "{version}"\n'.encode(),
    }
    meta = [
        "Metadata-Version: 2.1",
        f"Name: {name}",
        f"Version: {version}",
        f"Summary: {summary}",
        "Home-page: https://example.invalid/parity",
        "Author: Parity Test",
        "Author-email: parity@example.invalid",
        "License: MIT",
    ]
    for req in requires or []:
        meta.append(f"Requires-Dist: {req}")
    meta.append("")
    files[f"{dist}-{version}.dist-info/METADATA"] = ("\n".join(meta) + "\n").encode()
    files[f"{dist}-{version}.dist-info/WHEEL"] = (
        "Wheel-Version: 1.0\n"
        "Generator: bpip-parity\n"
        "Root-Is-Purelib: true\n"
        "Tag: py3-none-any\n"
        "\n"
    ).encode()
    record_lines = [f"{path},{record_hash(data)},{len(data)}" for path, data in files.items()]
    record_lines.append(f"{dist}-{version}.dist-info/RECORD,,")
    files[f"{dist}-{version}.dist-info/RECORD"] = ("\n".join(record_lines) + "\n").encode()

    path = wheel_dir / f"{dist}-{version}-py3-none-any.whl"
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for rel, data in files.items():
            zf.writestr(rel, data)


write_wheel("parity-dep", "1.0.0")
write_wheel("parity-dep", "0.0.1")
write_wheel("parity-app", "2.3.4", requires=["parity-dep>=1.0"])
write_wheel("Parity_Mixed", "0.1.0")
write_wheel("zzz-long-package-name", "10.0.0")
PY

HASH_FILE="$WORK/hash-fixture.bin"
printf 'bpip-parity-hash-fixture\n' >"$HASH_FILE"

# Healthy environment: app + dep + mixed-case + long name.
HEALTHY="$WORK/healthy"
bootstrap_venv "$HEALTHY"
HEALTHY_PY="$(venv_python "$HEALTHY")"
install_wheels "$HEALTHY_PY" \
  "$WHEEL_DIR/parity_dep-1.0.0-py3-none-any.whl" \
  "$WHEEL_DIR/parity_app-2.3.4-py3-none-any.whl" \
  "$WHEEL_DIR/Parity_Mixed-0.1.0-py3-none-any.whl" \
  "$WHEEL_DIR/zzz_long_package_name-10.0.0-py3-none-any.whl"

assert_parity "list (default columns)" "$HEALTHY_PY" list
assert_parity "list --format=columns" "$HEALTHY_PY" list --format=columns
assert_parity "list --format=freeze" "$HEALTHY_PY" list --format=freeze
assert_parity "list --format=json" "$HEALTHY_PY" list --format=json
assert_parity "freeze" "$HEALTHY_PY" freeze
assert_parity "freeze --all" "$HEALTHY_PY" freeze --all
assert_parity "check (clean)" "$HEALTHY_PY" check
assert_parity "show single package" "$HEALTHY_PY" show parity-app
assert_parity "show multiple packages" "$HEALTHY_PY" show parity-app parity-dep Parity_Mixed zzz-long-package-name
assert_parity "show missing package" "$HEALTHY_PY" show does-not-exist
assert_parity "hash sha256" "$HEALTHY_PY" hash "$HASH_FILE"
assert_parity "hash sha384" "$HEALTHY_PY" hash -a sha384 "$HASH_FILE"
assert_parity "hash sha512" "$HEALTHY_PY" hash --algorithm sha512 "$HASH_FILE"

# Broken environment: missing dependency.
MISSING="$WORK/missing-dep"
bootstrap_venv "$MISSING"
MISSING_PY="$(venv_python "$MISSING")"
install_wheels "$MISSING_PY" \
  "$WHEEL_DIR/parity_app-2.3.4-py3-none-any.whl"
assert_parity "check (missing dependency)" "$MISSING_PY" check

# Broken environment: installed dependency version does not satisfy Requires-Dist.
MISMATCH="$WORK/mismatch-dep"
bootstrap_venv "$MISMATCH"
MISMATCH_PY="$(venv_python "$MISMATCH")"
install_wheels "$MISMATCH_PY" \
  "$WHEEL_DIR/parity_dep-0.0.1-py3-none-any.whl" \
  "$WHEEL_DIR/parity_app-2.3.4-py3-none-any.whl"
assert_parity "check (version mismatch)" "$MISMATCH_PY" check

# uninstall -y on two identical fresh venvs.
UN_PIP="$WORK/uninstall-pip"
UN_BPIP="$WORK/uninstall-bpip"
bootstrap_venv "$UN_PIP"
bootstrap_venv "$UN_BPIP"
UN_PIP_PY="$(venv_python "$UN_PIP")"
UN_BPIP_PY="$(venv_python "$UN_BPIP")"
install_wheels "$UN_PIP_PY" \
  "$WHEEL_DIR/parity_dep-1.0.0-py3-none-any.whl" \
  "$WHEEL_DIR/parity_app-2.3.4-py3-none-any.whl"
install_wheels "$UN_BPIP_PY" \
  "$WHEEL_DIR/parity_dep-1.0.0-py3-none-any.whl" \
  "$WHEEL_DIR/parity_app-2.3.4-py3-none-any.whl"

UN_PIP_OUT="$WORK/uninstall.pip"
UN_BPIP_OUT="$WORK/uninstall.bpip"
UN_PIP_ERR="$WORK/uninstall.pip.err"
UN_BPIP_ERR="$WORK/uninstall.bpip.err"
set +e
"$UN_PIP_PY" -m pip --disable-pip-version-check --no-color --no-input uninstall -y parity-app \
  >"$UN_PIP_OUT" 2>"$UN_PIP_ERR"
UN_PIP_EC=$?
"$BPIP" --python "$UN_BPIP_PY" --no-color --no-input uninstall -y parity-app \
  >"$UN_BPIP_OUT" 2>"$UN_BPIP_ERR"
UN_BPIP_EC=$?
set -e

UN_OK=1
if [ "$UN_PIP_EC" -ne "$UN_BPIP_EC" ]; then
  UN_OK=0
  printf 'exit code mismatch for uninstall -y: pip=%s bpip=%s\n' "$UN_PIP_EC" "$UN_BPIP_EC" >&2
fi
if ! diff -u "$UN_PIP_OUT" "$UN_BPIP_OUT"; then
  UN_OK=0
  printf 'stdout mismatch for uninstall -y\n' >&2
fi

# Confirm both tools actually removed the package and left the dependency.
if "$UN_PIP_PY" -c 'import importlib.util,sys; sys.exit(0 if importlib.util.find_spec("parity_app") is None else 1)'; then
  :
else
  UN_OK=0
  echo "pip uninstall left parity_app importable" >&2
fi
if "$UN_BPIP_PY" -c 'import importlib.util,sys; sys.exit(0 if importlib.util.find_spec("parity_app") is None else 1)'; then
  :
else
  UN_OK=0
  echo "bpip uninstall left parity_app importable" >&2
fi
if ! "$UN_PIP_PY" -m pip --disable-pip-version-check show parity-dep >/dev/null; then
  UN_OK=0
  echo "pip uninstall removed parity-dep unexpectedly" >&2
fi
if ! "$UN_BPIP_PY" -m pip --disable-pip-version-check show parity-dep >/dev/null; then
  UN_OK=0
  echo "bpip uninstall removed parity-dep unexpectedly" >&2
fi
if "$UN_PIP_PY" -m pip --disable-pip-version-check show parity-app >/dev/null 2>&1; then
  UN_OK=0
  echo "pip uninstall left parity-app installed" >&2
fi
if "$BPIP" --python "$UN_BPIP_PY" show parity-app >/dev/null 2>&1; then
  UN_OK=0
  echo "bpip uninstall left parity-app installed" >&2
fi

if [ "$UN_OK" -eq 1 ]; then
  pass "uninstall -y (exit $UN_PIP_EC)"
else
  fail "uninstall -y"
  echo "----- pip stderr -----" >&2
  cat "$UN_PIP_ERR" >&2
  echo "----- bpip stderr -----" >&2
  cat "$UN_BPIP_ERR" >&2
fi

echo
echo "passed: $PASSED"
echo "failed: $FAILED"
if [ "$FAILED" -ne 0 ]; then
  exit 1
fi
echo "all parity checks matched pip $HOST_PIP_VERSION"
