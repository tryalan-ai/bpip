#!/usr/bin/env bash
set -euo pipefail

# Reproducible apples-to-apples benchmark suite: bpip (Blood) vs pip vs uv
# Based on Astral's uv BENCHMARKS.md workloads (trio, black, requests) + environment inspection.

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
BPIP="${BPIP:-$ROOT_DIR/bpip}"
PY="${PY:-/opt/homebrew/bin/python3}"
WORK="${WORK:-/tmp/bpip_bench}"

if [ ! -x "$BPIP" ]; then
  echo "Building release binary $BPIP..."
  (cd "$ROOT_DIR" && blood build bpip.main -o "$BPIP")
fi

mkdir -p "$WORK/cache/"{pip,uv,bpip}

cat > "$WORK/trio.in" <<'EOF'
sphinx >= 7.0
jinja2
sphinx_rtd_theme
sphinxcontrib-jquery
attrs >= 19.2.0
sortedcontainers
idna
outcome
sniffio
exceptiongroup >= 1.0.0rc9
EOF

rm -rf "$WORK/pip_host" "$WORK/inspect_venv" "$WORK/warm_tmp"
uv venv -q --seed -p "$PY" "$WORK/pip_host"
uv venv -q --seed -p "$PY" "$WORK/inspect_venv"
uv pip compile --cache-dir "$WORK/cache/uv" -p "$PY" "$WORK/trio.in" -o "$WORK/trio.lock.txt" --no-annotate -q

PIP_HOST="$WORK/pip_host/bin/python"
IPY="$WORK/inspect_venv/bin/python"

# Warm caches
$BPIP --python "$IPY" --cache-dir "$WORK/cache/bpip" install -q --no-compile -r "$WORK/trio.lock.txt"
uv venv -q --no-seed -p "$PY" "$WORK/warm_tmp"
uv pip install -q --cache-dir "$WORK/cache/uv" --python "$WORK/warm_tmp/bin/python" -r "$WORK/trio.lock.txt"
uv pip install -q --cache-dir "$WORK/cache/uv" --python "$WORK/warm_tmp/bin/python" black requests
$PIP_HOST -m pip --python "$WORK/warm_tmp/bin/python" --disable-pip-version-check --no-input --cache-dir "$WORK/cache/pip" install -q --no-compile -r "$WORK/trio.lock.txt"
$PIP_HOST -m pip --python "$WORK/warm_tmp/bin/python" --disable-pip-version-check --no-input --cache-dir "$WORK/cache/pip" install -q --no-compile black requests
$BPIP --python "$WORK/warm_tmp/bin/python" --cache-dir "$WORK/cache/bpip" install -q --no-compile black requests

# Verify 100% parity before timing
diff -u <("$IPY" -m pip list --disable-pip-version-check) <("$BPIP" --python "$IPY" list)
diff -u <("$IPY" -m pip freeze --disable-pip-version-check) <("$BPIP" --python "$IPY" freeze)
diff -u <("$IPY" -m pip check --disable-pip-version-check) <("$BPIP" --python "$IPY" check)

hyperfine --warmup 3 --runs 15 \
  --command-name "pip" "$IPY -m pip list --disable-pip-version-check" \
  --command-name "uv" "uv pip list --python $IPY" \
  --command-name "bpip" "$BPIP --python $IPY list"

hyperfine --warmup 3 --runs 15 \
  --command-name "pip" "$IPY -m pip freeze --disable-pip-version-check" \
  --command-name "uv" "uv pip freeze --python $IPY" \
  --command-name "bpip" "$BPIP --python $IPY freeze"

hyperfine --warmup 3 --runs 15 \
  --command-name "pip" "$IPY -m pip check --disable-pip-version-check" \
  --command-name "uv" "uv pip check --python $IPY" \
  --command-name "bpip" "$BPIP --python $IPY check"

hyperfine --warmup 2 --runs 8 \
  --prepare "rm -rf $WORK/run_venv && uv venv -q --no-seed -p $PY $WORK/run_venv" \
  --command-name "pip (--no-compile)" "$PIP_HOST -m pip --python $WORK/run_venv/bin/python --disable-pip-version-check --no-input --cache-dir $WORK/cache/pip install -q --no-compile requests" \
  --command-name "uv (clone)" "uv pip install -q --cache-dir $WORK/cache/uv --python $WORK/run_venv/bin/python requests" \
  --command-name "uv (copy)" "uv pip install -q --link-mode=copy --cache-dir $WORK/cache/uv --python $WORK/run_venv/bin/python requests" \
  --command-name "bpip (--no-compile)" "$BPIP --python $WORK/run_venv/bin/python --cache-dir $WORK/cache/bpip install -q --no-compile requests"

hyperfine --warmup 2 --runs 8 \
  --prepare "rm -rf $WORK/run_venv && uv venv -q --no-seed -p $PY $WORK/run_venv" \
  --command-name "pip (--no-compile)" "$PIP_HOST -m pip --python $WORK/run_venv/bin/python --disable-pip-version-check --no-input --cache-dir $WORK/cache/pip install -q --no-compile black" \
  --command-name "uv (clone)" "uv pip install -q --cache-dir $WORK/cache/uv --python $WORK/run_venv/bin/python black" \
  --command-name "uv (copy)" "uv pip install -q --link-mode=copy --cache-dir $WORK/cache/uv --python $WORK/run_venv/bin/python black" \
  --command-name "bpip (--no-compile)" "$BPIP --python $WORK/run_venv/bin/python --cache-dir $WORK/cache/bpip install -q --no-compile black"

hyperfine --warmup 2 --runs 6 \
  --prepare "rm -rf $WORK/run_venv && uv venv -q --no-seed -p $PY $WORK/run_venv" \
  --command-name "pip (--no-compile)" "$PIP_HOST -m pip --python $WORK/run_venv/bin/python --disable-pip-version-check --no-input --cache-dir $WORK/cache/pip install -q --no-compile -r $WORK/trio.lock.txt" \
  --command-name "uv (clone)" "uv pip install -q --cache-dir $WORK/cache/uv --python $WORK/run_venv/bin/python -r $WORK/trio.lock.txt" \
  --command-name "uv (copy)" "uv pip install -q --link-mode=copy --cache-dir $WORK/cache/uv --python $WORK/run_venv/bin/python -r $WORK/trio.lock.txt" \
  --command-name "bpip (--no-compile)" "$BPIP --python $WORK/run_venv/bin/python --cache-dir $WORK/cache/bpip install -q --no-compile -r $WORK/trio.lock.txt"

hyperfine --warmup 2 --runs 8 \
  --command-name "pip (--dry-run)" "$PIP_HOST -m pip --python $IPY --disable-pip-version-check --no-input --cache-dir $WORK/cache/pip install -q --dry-run --ignore-installed -r $WORK/trio.in" \
  --command-name "uv (pip compile)" "uv pip compile -q --cache-dir $WORK/cache/uv -p $PY $WORK/trio.in -o $WORK/uv_res_out.txt" \
  --command-name "bpip (--dry-run)" "$BPIP --python $IPY --cache-dir $WORK/cache/bpip install -q --dry-run --ignore-installed -r $WORK/trio.in"
