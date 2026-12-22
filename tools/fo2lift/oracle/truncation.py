#!/usr/bin/env python3
"""Extract and validate the exhaustive truncation table from decode-digest rows."""

import argparse
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import REF, sha256


def sizes(field, available):
    entries = field.split(b",")
    if not 0 <= available <= 16 or len(entries) != 16 or entries[available:] != [b"-"] * (16 - available):
        raise ValueError("Malformed truncation row")
    stopped = witness = False
    for length, entry in enumerate(entries[:available], 1):
        size = int(entry)
        if not 0 <= size <= min(15, length):
            raise ValueError("Impossible decoded size")
        if size == 0:
            stopped = True
        elif stopped:
            witness = True
    return witness


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ref", type=Path, default=REF)
    args = parser.parse_args()
    if not args.ref.resolve().is_relative_to(Path("/tmp/opencode")):
        parser.error("output must be inside /tmp/opencode")
    inputs = sorted((args.ref / "decode-digest").glob("*.tsv"))
    if not inputs:
        parser.error("no decode-digest rows")
    out = args.ref / "truncation"
    out.mkdir()
    for path in inputs:
        output = out / path.name
        count = detail_stops = probe_stops = 0
        with path.open("rb") as source, output.open("wb") as table:
            for line in source:
                offset, va, available, _, detail, probe = line.rstrip(b"\n").split(b"\t")
                length = int(available)
                detail_stops += sizes(detail, length)
                probe_stops += sizes(probe, length)
                table.write(b"\t".join((offset, va, available, detail, probe)) + b"\n")
                count += 1
        print(f"{path.name}: {count} offsets, {detail_stops} detail and {probe_stops} probe witnesses "
              f"{sha256(output)}", flush=True)

if __name__ == "__main__":
    main()
