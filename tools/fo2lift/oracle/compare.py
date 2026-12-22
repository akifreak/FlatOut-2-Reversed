"""Compare a candidate checkpoint tree against the pinned Python reference."""

import argparse
from itertools import zip_longest
import json
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import MAIN, REF, WORK, matches_running_oracle, sha256
from snapshot import normal_stats

CRLF = {
    "vtable_seeds.json", "rtti_seeds.json", "lift_stats.json", "d3dx_lift_stats.json",
    "fo2_lift_patches.h", "nfs_lw.h",
}


def comparable(path, stage, wine):
    data = path.read_bytes()
    if path.name == "catalog_reachable.json":
        return json.dumps(json.loads(data), sort_keys=True, indent=1).encode("ascii")
    if wine and (path.name in CRLF
                 or (stage == "dll-prepare-module" and path.name == "reloc_seeds.json")
                 or (stage in {"lw-strip", "lw-apply", "gen"} and re.fullmatch(r"(?:d3dx_)?recomp_\d+\.c", path.name))):
        data = data.replace(b"\r\n", b"\n")
    if path.name in {"lift_stats.json", "d3dx_lift_stats.json"}:
        return normal_stats(data)
    return data


def compare(stage, expected, actual, wine):
    left = {p.relative_to(expected) for p in expected.rglob("*") if p.is_file()}
    right = {p.relative_to(actual) for p in actual.rglob("*") if p.is_file()}
    if stage == "decode-digest":
        left.discard(Path("runtime.json"))
        right.discard(Path("runtime.json"))
    count = 0
    for name in sorted(left | right):
        if name not in left or name not in right:
            print(f"{stage}/{name}: {'missing' if name in left else 'extra'}")
            count += 1
            continue
        reference, candidate = expected / name, actual / name
        a, b = sha256(reference), sha256(candidate)
        if a == b:
            continue
        x, y = comparable(reference, stage, False), comparable(candidate, stage, wine)
        if x == y:
            continue
        line = next(i for i, pair in enumerate(zip_longest(x.splitlines(keepends=True),
                                                           y.splitlines(keepends=True)), 1)
                    if pair[0] != pair[1])
        print(f"{stage}/{name}: {a} {b} first differing line {line}")
        count += 1
    print(f"{stage}: {len(left)} reference files, {len(right)} candidate files, {count} differences")
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ref", type=Path, default=REF)
    parser.add_argument("--main", type=Path, default=MAIN)
    parser.add_argument("--game", type=Path)
    parser.add_argument("--wine-python", action="store_true", help="normalise documented Wine-Python CRLF")
    parser.add_argument("subcommand", help="exact checkpoint directory name, tool name, or final")
    parser.add_argument("candidate", type=Path, nargs="?", default=WORK / "candidate",
                        help="directory mirroring ref-r4, including pins.json")
    args = parser.parse_args()
    game = args.game or args.main / "assets/FlatOut2"
    try:
        recorded = json.loads((args.ref / "pins.json").read_bytes())
        candidate = json.loads((args.candidate / "pins.json").read_bytes())
        if recorded != candidate or not matches_running_oracle(recorded, args.main, game):
            parser.exit(2, "REFUSED: pins.json does not match the candidate and running oracle\n")
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(2, f"REFUSED: pins.json could not be verified ({type(error).__name__})\n")

    command = args.subcommand
    scopes = {
        "prepare-module": ["dll-prepare-module"], "reachable-filter": ["dll-reachable-filter"],
        "lift": ["exe-lift", "dll-lift"], "final": ["gen", "include"],
        "lw": ["lw-strip", "lw-analyze", "lw-apply", "lw-header"],
        "vtable-scan": ["exe-vtable-scan"], "rtti": ["exe-rtti"], "reloc-seeds": ["exe-reloc-seeds"],
        "sled-seeds": ["exe-sled-seeds"], "data-pointer-rescue": ["exe-data-pointer-rescue"],
    }
    if command in {"merge-seeds", "catalog", "jump-table-seeds"}:
        stages = sorted(p.name for p in args.ref.iterdir()
                        if re.fullmatch(rf"(exe|dll)-{command}\.pass[1-4]", p.name))
    else:
        stages = scopes.get(command, [command])
    if not stages or any(not re.fullmatch(r"[\w.-]+", stage) or stage in {".", ".."}
                         or not (args.ref / stage).is_dir() for stage in stages):
        parser.exit(2, "REFUSED: missing or unknown reference checkpoint\n")
    try:
        differences = sum(compare(stage, args.ref / stage, args.candidate / stage, args.wine_python)
                          for stage in stages)
    except (OSError, ValueError) as error:
        parser.exit(2, f"REFUSED: checkpoint could not be compared ({type(error).__name__})\n")
    print("DIFFERENT" if differences else "IDENTICAL")
    return bool(differences)


if __name__ == "__main__":
    sys.exit(main())
