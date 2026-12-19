#!/usr/bin/env python3
"""Run C11 tests, optionally comparing the implementations with the local lift."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
GEN = ROOT / "build/gen"


def guest_data():
    # lift.sh pins this image. Its .rdata and initialized .data sections
    # are contiguous and have the same file offsets as their RVAs.
    path = ROOT / "build/lift/FlatOut2.exe"
    if not path.is_file():
        raise SystemExit("Missing build/lift/FlatOut2.exe. Run tools/recomp/lift.sh first.")
    image = path.read_bytes()
    if hashlib.md5(image, usedforsecurity=False).hexdigest() != "1f8cae2b47276ca134750ba438aa35ca":
        raise SystemExit(f"Unexpected game version in {path}")
    return image[0x252000:0x29E000]


def extract_reference(destination):
    # Select functions by symbol, since file numbers can change on a new lift.
    cases = [HERE / "compare.c", *HERE.glob("compare_*.inc")]
    code = "\n".join(p.read_text() for p in cases)
    symbols = set(re.findall(r"\bsub_[0-9A-F]{8}\b", code))
    symbols.difference_update(re.findall(r"void (sub_[0-9A-F]{8})\(void\) {", code))
    # Slerp calls asin. Include the guest CRT entry, classifier and computation.
    symbols.update(("sub_0064F050", "sub_0060D818", "sub_0064F06D"))
    if not (GEN / "nfs_lw.h").is_file():
        raise SystemExit("Missing local lift. Run tools/recomp/lift.sh first.")
    with destination.open("wb") as out:
        for path in sorted(GEN.glob("recomp_[0-9]*.c")):
            data = path.read_bytes()
            for name in sorted(symbols):
                start = data.find(f"\nvoid {name}(void) {{\n".encode())
                if start < 0:
                    continue
                end = data.index(b"\n}\n", start)
                out.write(data[start:end + 3])
                symbols.remove(name)
            if not symbols:
                return
    raise SystemExit(f"Missing lifted functions: {sorted(symbols)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lift", action="store_true", help="also compare against the generated guest")
    args = parser.parse_args()
    cc = os.environ.get("CC", "clang")
    common = [cc, "-O2", "-ffp-contract=off", "-fno-math-errno", "-I", ROOT / "src"]
    sources = sorted((ROOT / "src").glob("*/*.c"))
    with tempfile.TemporaryDirectory() as work:
        tmp = Path(work)
        strict = [*common, "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic"]
        objects = []
        for source in sources:
            obj = tmp / f"{source.parent.name}_{source.stem}.o"
            subprocess.run([*strict, "-c", source, "-o", obj], check=True)
            objects.append(obj)
        for test in sorted(HERE.glob("test_*.c")):
            exe = tmp / test.stem
            subprocess.run([*strict, *objects, test, "-lm", "-o", exe], check=True)
            subprocess.run([exe], check=True)
            print(f"{test.stem} passed", flush=True)
        if args.lift:
            extract_reference(tmp / "lifted.inc")
            guest = ROOT / "external/flatout2-portmaster/runtime/guest"
            exe = tmp / "compare"
            subprocess.run([*common, "-std=gnu11", "-fno-strict-aliasing", "-fwrapv",
                            "-DRECOMP_TLS_STRUCT", "-DRECOMP_X87_WINDOW", "-DRECOMP_TLS=__thread",
                            "-I", tmp, "-I", GEN, "-I", ROOT / "tools/recomp/include",
                            "-I", guest, *objects, ROOT / "tools/recomp/rotation_guest.c",
                            ROOT / "tools/recomp/physics_guest.c",
                            HERE / "compare.c", "-lm", "-o", exe], check=True)
            subprocess.run([exe], input=guest_data(), check=True)


if __name__ == "__main__":
    main()
