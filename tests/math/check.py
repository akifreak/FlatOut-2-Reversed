#!/usr/bin/env python3
"""Run C11 tests, optionally comparing the implementations with the local lift."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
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
    # The box collider constructs and destroys a temporary array of vectors.
    symbols.update(("sub_00401990", "sub_00401960"))
    # Slerp calls asin. Include the guest CRT entry, classifier and computation.
    symbols.update(("sub_0064F050", "sub_0060D818", "sub_0064F06D"))
    # The sweep's batch update allocates its list of old centers on the stack.
    symbols.add("sub_006042B0")
    # The world grows its list of queued bodies with the lifted vector code.
    symbols.add("sub_0054C7A0")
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
                function = data[start:end + 3]
                if name == "sub_00566C40":
                    # Observe the selected axis before contact generation reuses its frame.
                    label = b"\nL_00567D20:\n"
                    if function.count(label) != 1:
                        raise SystemExit("Missing box contact axis checkpoint")
                    function = function.replace(label, label + b"    observe_box_axis(esi, esp);\n")
                if name == "sub_00574A50":
                    # Record the eleven arguments before the solver uses their slots as scratch.
                    label = b"\nL_00574A50:\n"
                    if function.count(label) != 1:
                        raise SystemExit("Missing LCP solver entry")
                    function = function.replace(label, label + b"    observe_lcp_solver(esp);\n")
                if name == "sub_0056C850":
                    # The step's calls go through the harness (compare_worldstep.inc): stand-ins or the lifted callees.
                    callees = {"00565F10": 1, "00564A20": 1, "005692B0": 1, "00573780": 2, "0056EA50": 1, "00565DC0": 1}
                    for callee, calls in callees.items():
                        call = f"RECOMP_CALL(sub_{callee});".encode()
                        if function.count(call) != calls:
                            raise SystemExit(f"Unexpected calls of {callee} in the world step")
                        function = function.replace(call, f"RECOMP_CALL(ws_lift_{callee});".encode())
                    # The x87 scheme reads the depth change a call leaves: none, for the callees and so for the shims.
                    function = "".join(f"void ws_lift_{callee}(void);\n#define NFS_FPD_ws_lift_{callee} (0)\n"
                                       for callee in callees).encode() + function
                out.write(function)
                symbols.remove(name)
            if not symbols:
                return
    raise SystemExit(f"Missing lifted functions: {sorted(symbols)}")


def adapter_names():
    targets = (ROOT / "tools/recomp/readable_targets.sh").read_text()
    names = re.findall(r"\bsub_[0-9A-F]{8}\b", targets)
    if not names or len(set(names)) != len(names):
        raise SystemExit("Empty or duplicate adapter list")
    return names


def check_linked(exe):
    # A retained definition can bind a call inside its own translation unit
    # even when the dispatch table already points at the adapter.
    if not exe.is_file():
        raise SystemExit(f"Missing executable: {exe}")
    output = subprocess.check_output(["nm", "--defined-only", exe], text=True)
    symbols = {line.split()[-1] for line in output.splitlines() if line.strip()}
    names = adapter_names()
    for name in names:
        if name in symbols or "__wrap_" + name not in symbols:
            raise SystemExit(f"{exe}: expected only the adapter for {name}")
    print(f"{exe}: verified {len(names)} linked adapters", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lift", action="store_true", help="also compare against the generated guest")
    parser.add_argument("--sanitize", action="store_true",
                        help="run with AddressSanitizer and UndefinedBehaviorSanitizer")
    parser.add_argument("--linked", type=Path, action="append", default=[], metavar="EXE",
                        help="check adapter symbols in an unstripped Linux or Windows build with nm")
    args = parser.parse_args()
    subprocess.run([sys.executable, "-I", HERE / "test_readable_guest.py"], check=True)
    for exe in args.linked:
        check_linked(exe)
    cc = os.environ.get("CC", "clang")
    common = [cc, "-O2", "-ffp-contract=off", "-fno-math-errno", "-I", ROOT / "src"]
    if args.sanitize:
        common.extend(["-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                       "-fno-omit-frame-pointer"])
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
            with (tmp / "adapters.inc").open("w") as out:
                for name in adapter_names():
                    print(f"ADAPTER({name})", file=out)
            guest = ROOT / "external/flatout2-portmaster/runtime/guest"
            exe = tmp / "compare"
            subprocess.run([*common, "-std=gnu11", "-fno-strict-aliasing", "-fwrapv",
                            "-DRECOMP_TLS_STRUCT", "-DRECOMP_X87_WINDOW", "-DRECOMP_TLS=__thread",
                            "-I", tmp, "-I", GEN, "-I", ROOT / "tools/recomp/include",
                            "-I", guest, *objects,
                            *sorted((ROOT / "tools/recomp").glob("*_guest.c")),
                            HERE / "compare.c", "-lm", "-o", exe], check=True)
            subprocess.run([exe], input=guest_data(), check=True, timeout=1800)


if __name__ == "__main__":
    main()
