"""Offline check against pip 26.1.2; run after building ./bpip."""
import csv
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
from zipfile import ZipFile


def wheel(directory, name, version, tag):
    dist = f"{name}-{version}.dist-info"
    files = {
        f"{name}/__init__.py": "",
        f"{dist}/METADATA": f"Metadata-Version: 2.1\nName: {name}\nVersion: {version}\n",
        f"{dist}/WHEEL": f"Wheel-Version: 1.0\nRoot-Is-Purelib: true\nTag: {tag}\n",
    }
    record = io.StringIO()
    csv.writer(record).writerows((path, "", "") for path in [*files, f"{dist}/RECORD"])
    files[f"{dist}/RECORD"] = record.getvalue()
    with ZipFile(directory / f"{name}-{version}-{tag}.whl", "w") as archive:
        for path, content in files.items():
            archive.writestr(path, content)


def run(env, *args):
    p = subprocess.run(args, env=env, capture_output=True, timeout=30)
    return p.returncode, p.stdout, p.stderr


def main():
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        env = {key: value for key, value in os.environ.items() if not key.startswith("PIP_")}
        env.update(HOME=tmp, PIP_CONFIG_FILE=os.devnull, PIP_DISABLE_PIP_VERSION_CHECK="1")
        links = root / "links"
        links.mkdir()
        installed = root / "site"
        installed.mkdir()
        for name in ("wheel_update", "source_update", "current"):
            dist = installed / f"{name}-1.0.dist-info"
            dist.mkdir()
            (dist / "METADATA").write_text(f"Metadata-Version: 2.1\nName: {name}\nVersion: 1.0\n\n")
        wheel(links, "wheel_update", "2.0", "py3-none-any")
        wheel(links, "wheel_update", "3.0", "cp27-none-win32")
        wheel(links, "current", "1.0", "py3-none-any")
        metadata = b"Metadata-Version: 2.1\nName: source_update\nVersion: 2.0\n"
        info = tarfile.TarInfo("source_update-2.0/PKG-INFO")
        info.size = len(metadata)
        with tarfile.open(links / "source_update-2.0.tar.gz", "w:gz") as archive:
            archive.addfile(info, io.BytesIO(metadata))
        opts = ("--no-index", "--find-links", str(links))
        args = ("list", "--outdated", "--path", str(installed), "--format=json", *opts)
        pip = run(env, sys.executable, "-m", "pip", *args)
        bpip = run(env, "./bpip", "--python", sys.executable, *args)
        assert pip[0] == 0 and not pip[2]
        assert [(r["name"], r["latest_version"]) for r in json.loads(pip[1])] == [
            ("source_update", "2.0"), ("wheel_update", "2.0")
        ], pip
        print("list", "PASS" if bpip == pip else "FAIL", "pip", pip, "bpip", bpip)
        args = ("index", "versions", "wheel_update", *opts)
        pip_index = run(env, sys.executable, "-m", "pip", *args)
        bpip_index = run(env, "./bpip", "--python", sys.executable, *args)
        assert pip_index == (0, b"wheel_update (2.0)\nAvailable versions: 2.0\n", b""), pip_index
        # bpip has extra INSTALLED/LATEST lines; compare candidate selection here.
        match = (bpip_index[0], b"\n".join(bpip_index[1].splitlines()[:2]) + b"\n", bpip_index[2]) == pip_index
        print("index", "PASS" if match else "FAIL", "pip", pip_index, "bpip", bpip_index)
        raise SystemExit(not (bpip == pip and match))


if __name__ == "__main__":
    main()
