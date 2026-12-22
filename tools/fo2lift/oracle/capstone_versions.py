#!/usr/bin/env python3
"""Compare the pinned Linux wheel to local Linux and Wine wheel runs."""

import argparse
import itertools
import json
import os
from pathlib import Path
import subprocess
import sys
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import MAIN, REF, WORK, write_json

HERE = Path(__file__).resolve().parent
WINDOWS_PYTHON = "3.12.10"


def command(label, args, env):
    status = subprocess.run(args, check=False, env=env, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL).returncode
    if status:
        raise RuntimeError(f"{label}: exit {status}")


def offset_counts(reference, candidate):
    counts = {}
    for path in sorted(reference.glob("*.tsv")):
        count = 0
        with path.open("rb") as a, (candidate / path.name).open("rb") as b:
            for left, right in itertools.zip_longest(a, b):
                if left is None or right is None or left.split(b"\t", 2)[:2] != right.split(b"\t", 2)[:2]:
                    raise RuntimeError(f"{path.name}: offset sets differ")
                count += left != right
        counts[path.name] = count
    if not counts:
        raise RuntimeError("No reference digest files")
    return counts


def wine_path(path):
    return "Z:" + str(path.resolve()).replace("/", "\\")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--main", type=Path, default=MAIN)
    parser.add_argument("--ref", type=Path, default=REF)
    parser.add_argument("--work", type=Path, default=WORK / "capstone-versions")
    args = parser.parse_args()
    for path in (args.ref, args.work):
        if not path.resolve().is_relative_to(Path("/tmp/opencode")):
            parser.error("output must be inside /tmp/opencode")
    baseline = args.ref / "decode-digest"
    if json.loads((baseline / "runtime.json").read_bytes())["capstone"] != "5.0.9":
        parser.error("expected Linux Capstone 5.0.9 oracle")
    args.work.mkdir(parents=True)
    output = args.ref / "capstone-versions"
    output.mkdir()
    env = os.environ.copy()
    env.update(TMPDIR=str(args.work), WINEPREFIX=str(args.work / "wine"), WINEDEBUG="-all",
               WINEDLLOVERRIDES="winemenubuilder.exe=d", PIP_NO_CACHE_DIR="1", PIP_DISABLE_PIP_VERSION_CHECK="1")
    env.pop("LIBCAPSTONE_PATH", None)
    linux = args.work / "venv"
    versions = ("5.0.6", "5.0.9")
    pefile = json.loads((baseline / "runtime.json").read_bytes())["pefile"]
    command("linux-venv", [sys.executable, "-IB", "-m", "venv", linux], env)
    linux_python = linux / "bin/python"
    command("linux-wheels", [linux_python, "-IB", "-m", "pip", "install", "--only-binary=:all:",
                             "capstone==5.0.6", f"pefile=={pefile}"], env)
    exe = args.main / "assets/FlatOut2/FlatOut2.exe"
    dll = args.ref / "dll-prepare-module/d3dx9_30.dll"
    pcrecomp = args.main / "build/pcrecomp"

    def digest(label, python, version, path=str):
        print(f"{label}: start", flush=True)
        destination = output / label
        command(label, [*python, "-IBu", path(HERE / "decode_digest.py"), "--pcrecomp", path(pcrecomp),
                        "--image", path(exe), "--image", path(dll), "--out", path(destination)], env)
        runtime = json.loads((destination / "runtime.json").read_bytes())
        if runtime["capstone"] != version:
            raise RuntimeError(f"{label}: unexpected wheel version")
        return destination

    def report(left, right):
        label = f"{left.name}-vs-{right.name}"
        counts = offset_counts(left, right)
        for name, count in counts.items():
            print(f"{label}/{name}: {count} differing offsets", flush=True)
        write_json(output / f"{label}.json", counts)
        return sum(counts.values())

    linux_result = digest("linux-5.0.6", [linux_python], "5.0.6")
    report(baseline, linux_result)

    embed = f"python-{WINDOWS_PYTHON}-embed-amd64.zip"
    url = f"https://www.python.org/ftp/python/{WINDOWS_PYTHON}/{embed}"
    command("windows-python", ["curl", "--fail", "--silent", "--show-error", "--location",
                               "--output", args.work / embed, url], env)
    pe_dir = args.work / "pefile-wheel"
    pip = [linux_python, "-IB", "-m", "pip", "download", "--only-binary=:all:", "--no-deps",
           "--platform", "win_amd64", "--python-version", "3.12", "--dest"]
    command("windows-pefile", [*pip, pe_dir, f"pefile=={pefile}"], env)
    windows_results = []
    current_differences = 0
    for version in versions:
        label = f"wine-{version}"
        win_python = args.work / label
        win_python.mkdir()
        wheel_dir = args.work / f"wheel-{version}"
        command(label + "-wheel", [*pip, wheel_dir, f"capstone=={version}"], env)
        for archive in (args.work / embed, *pe_dir.glob("*.whl"), *wheel_dir.glob("*.whl")):
            with zipfile.ZipFile(archive) as source:
                source.extractall(win_python)
        destination = digest(label, ["wine", str(win_python / "python.exe")], version, wine_path)
        windows_results.append(destination)
        current_differences = report(baseline, destination)
    report(*windows_results)
    if current_differences:
        raise RuntimeError("Linux and Wine Capstone 5.0.9 differ")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError) as error:
        sys.exit(str(error))
