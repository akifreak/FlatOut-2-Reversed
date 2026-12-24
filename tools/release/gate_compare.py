#!/usr/bin/env python3
"""Compare the generated files of two work folders (the Linux and the Wine build of the same release).

    python3 -I gate_compare.py <work A> <work B> --names FILE [--crlf-list FILE]

Dev only (gate.sh). Compares <work>/build/gen and <work>/build/include file by file. A pair counts as
  identical     byte for byte
  crlf          the same after removing carriage returns, AND the path matches a pattern of the CRLF list (the
                files Wine's Python writes with CRLF; default tools/release/gate-crlf.txt, one fnmatch pattern per
                line relative to build/, # comments)
  stats         lift_stats.json files equal after removing every "seconds" field (a timing, not an output)
  unexplained   anything else, including a file in only one tree
Only counts go to stdout (they may end up in a report); the names of differing files go to --names. Exit code 1 if
anything is unexplained. Nothing here executes the files."""

import argparse
import fnmatch
import json
from pathlib import Path
import sys


def tree(root):
    files = {}
    for sub in ("gen", "include"):
        base = root / "build" / sub
        if not base.is_dir():
            continue
        for p in sorted(base.rglob("*")):
            if p.is_file() and not p.is_symlink():
                files[f"{sub}/{p.relative_to(base).as_posix()}"] = p
    return files


def strip_seconds(value):
    if isinstance(value, dict):
        return {k: strip_seconds(v) for k, v in value.items() if k != "seconds"}
    if isinstance(value, list):
        return [strip_seconds(v) for v in value]
    return value


def classify(rel, a, b, patterns):
    da, db = a.read_bytes(), b.read_bytes()
    if da == db:
        return "identical"
    if da.replace(b"\r\n", b"\n") == db.replace(b"\r\n", b"\n") and any(fnmatch.fnmatchcase(rel, p) for p in patterns):
        return "crlf"
    if rel.endswith("lift_stats.json"):
        try:
            if strip_seconds(json.loads(da)) == strip_seconds(json.loads(db)):
                return "stats"
        except ValueError:
            pass
    return "unexplained"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("a", type=Path)
    parser.add_argument("b", type=Path)
    parser.add_argument("--names", type=Path, required=True)
    parser.add_argument("--crlf-list", type=Path, default=Path(__file__).with_name("gate-crlf.txt"))
    args = parser.parse_args()
    patterns = []
    if args.crlf_list.is_file():
        patterns = [line.strip() for line in args.crlf_list.read_text().splitlines()
                    if line.strip() and not line.lstrip().startswith("#")]
    ta, tb = tree(args.a), tree(args.b)
    if not ta or not tb:
        print("compare: a work folder has no build/gen or build/include", file=sys.stderr)
        return 1
    counts = {"identical": 0, "crlf": 0, "stats": 0, "unexplained": 0, "only_in_a": 0, "only_in_b": 0}
    names = []
    for rel in sorted(set(ta) | set(tb)):
        if rel not in tb:
            counts["only_in_a"] += 1
            names.append(f"only in A: {rel}")
        elif rel not in ta:
            counts["only_in_b"] += 1
            names.append(f"only in B: {rel}")
        else:
            kind = classify(rel, ta[rel], tb[rel], patterns)
            counts[kind] += 1
            if kind != "identical":
                names.append(f"{kind}: {rel}")
    args.names.write_text("\n".join(names) + ("\n" if names else ""))
    print("compare: " + ", ".join(f"{k} {v}" for k, v in counts.items()))
    return 1 if counts["unexplained"] or counts["only_in_a"] or counts["only_in_b"] else 0


if __name__ == "__main__":
    sys.exit(main())
