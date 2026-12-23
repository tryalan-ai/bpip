#!/usr/bin/env python3
"""Run bpip vs uv (and optionally pip) hyperfine benchmarks and print a Markdown summary table."""
import json
import os
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
WORK = os.environ.get("WORK", "/tmp/bpip_bench")
BPIP = os.environ.get("BPIP", os.path.join(ROOT, "bpip"))
PY = os.environ.get("PY", "/opt/homebrew/bin/python3")
PIP_HOST = f"{WORK}/pip_host/bin/python"
IPY = f"{WORK}/inspect_venv/bin/python"
INCLUDE_PIP = "--with-pip" in sys.argv

SUITES = [
    ("list (30p)", "iter_list.json", 3, 15, None, [
        ("pip 26.1.2", f"{IPY} -m pip list --disable-pip-version-check"),
        ("uv 0.14.0", f"uv pip list --python {IPY}"),
        ("bpip", f"{BPIP} --python {IPY} list"),
    ]),
    ("freeze (30p)", "iter_freeze.json", 3, 15, None, [
        ("pip 26.1.2", f"{IPY} -m pip freeze --disable-pip-version-check"),
        ("uv 0.14.0", f"uv pip freeze --python {IPY}"),
        ("bpip", f"{BPIP} --python {IPY} freeze"),
    ]),
    ("check (30p)", "iter_check.json", 3, 15, None, [
        ("pip 26.1.2", f"{IPY} -m pip check --disable-pip-version-check"),
        ("uv 0.14.0", f"uv pip check --python {IPY}"),
        ("bpip", f"{BPIP} --python {IPY} check"),
    ]),
    ("install requests (5p)", "iter_req.json", 2, 8,
     f"rm -rf {WORK}/run_venv && uv venv -q --no-seed -p {PY} {WORK}/run_venv", [
        ("pip 26.1.2", f"{PIP_HOST} -m pip --python {WORK}/run_venv/bin/python --disable-pip-version-check --no-input --cache-dir {WORK}/cache/pip install -q --no-compile requests"),
        ("uv 0.14.0", f"uv pip install -q --cache-dir {WORK}/cache/uv --python {WORK}/run_venv/bin/python requests"),
        ("bpip", f"{BPIP} --python {WORK}/run_venv/bin/python --cache-dir {WORK}/cache/bpip install -q --no-compile requests"),
    ]),
    ("install black (7p)", "iter_black.json", 2, 8,
     f"rm -rf {WORK}/run_venv && uv venv -q --no-seed -p {PY} {WORK}/run_venv", [
        ("pip 26.1.2", f"{PIP_HOST} -m pip --python {WORK}/run_venv/bin/python --disable-pip-version-check --no-input --cache-dir {WORK}/cache/pip install -q --no-compile black"),
        ("uv 0.14.0", f"uv pip install -q --cache-dir {WORK}/cache/uv --python {WORK}/run_venv/bin/python black"),
        ("bpip", f"{BPIP} --python {WORK}/run_venv/bin/python --cache-dir {WORK}/cache/bpip install -q --no-compile black"),
    ]),
    ("install trio (29p)", "iter_trio.json", 2, 8,
     f"rm -rf {WORK}/run_venv && uv venv -q --no-seed -p {PY} {WORK}/run_venv", [
        ("pip 26.1.2", f"{PIP_HOST} -m pip --python {WORK}/run_venv/bin/python --disable-pip-version-check --no-input --cache-dir {WORK}/cache/pip install -q --no-compile -r {WORK}/trio.lock.txt"),
        ("uv 0.14.0", f"uv pip install -q --cache-dir {WORK}/cache/uv --python {WORK}/run_venv/bin/python -r {WORK}/trio.lock.txt"),
        ("bpip", f"{BPIP} --python {WORK}/run_venv/bin/python --cache-dir {WORK}/cache/bpip install -q --no-compile -r {WORK}/trio.lock.txt"),
    ]),
    ("install trio with bytecode (29p)", "iter_pyc.json", 2, 8,
     f"rm -rf {WORK}/run_venv && uv venv -q --no-seed -p {PY} {WORK}/run_venv", [
        ("pip 26.1.2", f"{PIP_HOST} -m pip --python {WORK}/run_venv/bin/python --disable-pip-version-check --no-input --cache-dir {WORK}/cache/pip install -q -r {WORK}/trio.lock.txt"),
        ("uv 0.14.0", f"uv pip install -q --compile-bytecode --cache-dir {WORK}/cache/uv --python {WORK}/run_venv/bin/python -r {WORK}/trio.lock.txt"),
        ("bpip", f"{BPIP} --python {WORK}/run_venv/bin/python --cache-dir {WORK}/cache/bpip install -q -r {WORK}/trio.lock.txt"),
    ]),
    ("resolve trio.in (29p)", "iter_resolve.json", 2, 10, None, [
        ("pip 26.1.2", f"{PIP_HOST} -m pip --python {IPY} --disable-pip-version-check --no-input --cache-dir {WORK}/cache/pip install -q --dry-run --ignore-installed -r {WORK}/trio.in"),
        ("uv 0.14.0", f"uv pip compile -q --cache-dir {WORK}/cache/uv -p {PY} {WORK}/trio.in -o {WORK}/uv_res_out.txt"),
        ("bpip", f"{BPIP} --python {IPY} --cache-dir {WORK}/cache/bpip install -q --dry-run --ignore-installed -r {WORK}/trio.in"),
    ]),
]

only_filter = [a for a in sys.argv[1:] if not a.startswith("--")]

# Always verify parity first
for sub in ("list", "freeze", "check"):
    p1 = subprocess.check_output([IPY, "-m", "pip", sub, "--disable-pip-version-check"], text=True)
    p2 = subprocess.check_output([BPIP, "--python", IPY, sub], text=True)
    if p1 != p2:
        print(f"PARITY FAILURE on `pip {sub}`!", file=sys.stderr)
        sys.exit(1)
print("PARITY CHECK PASSED (list, freeze, check = 100% byte-for-byte match)\n")

rows = []
for title, jname, warmup, runs, prepare, cmds in SUITES:
    if only_filter and not any(tok in title for tok in only_filter):
        continue
    jpath = os.path.join(WORK, jname)
    hf = ["hyperfine", "--warmup", str(warmup), "--runs", str(runs), "--export-json", jpath]
    if prepare:
        hf += ["--prepare", prepare]
    active_cmds = cmds if INCLUDE_PIP else [c for c in cmds if not c[0].startswith("pip")]
    for name, cmd in active_cmds:
        hf += ["--command-name", name, cmd]
    subprocess.run(hf, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    with open(jpath) as f:
        data = json.load(f)
    by_name = {}
    for r in data["results"]:
        wt = r["summary"]["time_wall_clock"]
        rss = r["summary"]["memory_peak_resident"]["mean"] / (1024 * 1024)
        by_name[r["name"]] = (wt["mean"] * 1000, wt["median"] * 1000, wt["min"] * 1000, rss)
    rows.append((title, by_name))

print("| Benchmark | pip 26.1.2 (mean / med) | uv 0.14.0 (mean / med) | bpip (mean / med) | bpip vs pip | bpip vs uv | bpip RSS |")
print("|---|---:|---:|---:|---:|---:|---:|")
for title, by_name in rows:
    uv = by_name.get("uv 0.14.0")
    bp = by_name.get("bpip")
    ratio = (uv[0] / bp[0]) if (uv and bp) else 0.0
    uv_s = f"{uv[0]:.1f} / {uv[1]:.1f} ms" if uv else "-"
    bp_s = f"**{bp[0]:.1f} / {bp[1]:.1f} ms**" if bp else "-"
    rss_s = f"{bp[3]:.1f} MiB" if bp else "-"
    pip = by_name.get("pip 26.1.2")
    pip_s = f"{pip[0]:.1f} / {pip[1]:.1f} ms" if pip else "-"
    pip_x = f"**{pip[0] / bp[0]:.1f}x**" if (pip and bp) else "-"
    print(f"| {title} | {pip_s} | {uv_s} | {bp_s} | {pip_x} | **{ratio:.2f}x** | {rss_s} |")
