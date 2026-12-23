#!/usr/bin/env bash
# Cold install of a requirements file: empty cache and fresh venv every time, tools interleaved so
# network drift hits all of them. Downloads the full set once per tool per round.
# usage: bench/cold_install.sh REQUIREMENTS [ROUNDS]     env: BPIP, UV, PYTHON
set -euo pipefail
REQ=${1:?usage: cold_install.sh REQUIREMENTS [ROUNDS]}
ROUNDS=${2:-5}
BPIP=${BPIP:-./bpip}
UV=${UV:-uv}
PY=${PYTHON:-python3}
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
"$UV" venv -q --no-seed -p "$PY" "$WORK/pip"
"$UV" pip install -q --python "$WORK/pip/bin/python" pip==26.1.2

install() { # tool venv-python cache
    case $1 in
        uv) "$UV" pip install -q --cache-dir "$3" --python "$2" -r "$REQ" ;;
        bpip) "$BPIP" --python "$2" --cache-dir "$3" install -q --no-compile -r "$REQ" ;;
        pip) "$WORK/pip/bin/python" -m pip --python "$2" --cache-dir "$3" install -q --no-compile \
            --disable-pip-version-check -r "$REQ" ;;
    esac
}

for round in $(seq "$ROUNDS"); do
    for tool in uv bpip pip; do
        dir="$WORK/$round-$tool"
        "$UV" venv -q --no-seed -p "$PY" "$dir/venv"
        start=$("$PY" -c 'import time; print(time.time())')
        install "$tool" "$dir/venv/bin/python" "$dir/cache"
        "$PY" -c 'import sys, time; print(f"{sys.argv[1]} {time.time() - float(sys.argv[2]):.2f}")' \
            "$tool" "$start" | tee -a "$WORK/times"
    done
done
"$PY" - "$WORK/times" <<'PY'
import statistics, sys
runs = {}
for line in open(sys.argv[1]):
    tool, secs = line.split()
    runs.setdefault(tool, []).append(float(secs))
for tool, secs in runs.items():
    print(f"{tool:5} median {statistics.median(secs):.2f} s  range {min(secs):.2f}-{max(secs):.2f} s")
PY
