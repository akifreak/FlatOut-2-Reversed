#!/usr/bin/env python3
"""Check and compare physics traces of an automated race (FO2_PHYSICS_TRACE, patch 0036).

  race_check.py check   <trace> [--min-steps N] [--min-cars N]
  race_check.py compare <a> <b>        steps keyed by number, bit for bit; prints how far they agree
  race_check.py info    <trace>
  race_check.py counts  <counts.txt>   the calls the game made into each readable function (build-counts.sh)

A trace starts with "FO2T" and the version 1; a record is "STEP", the step number, the body count, then 32 words per
body: transform (16 floats), orientation (4), velocity (3), angular velocity (3), state, group, force (3), mass.
"""
import math
import struct
import sys

MAGIC, VERSION, STEP = 0x54324F46, 1, 0x50455453
WORDS = 32


def load(path):
    data = open(path, "rb").read()
    if len(data) < 8 or struct.unpack_from("<II", data)[0] != MAGIC or struct.unpack_from("<II", data)[1] != VERSION:
        raise SystemExit(f"{path}: not a physics trace")
    steps, pos = [], 8
    while pos + 12 <= len(data):
        marker, number, count = struct.unpack_from("<III", data, pos)
        if marker != STEP:
            raise SystemExit(f"{path}: bad record at byte {pos}")
        pos += 12
        end = pos + 4 * WORDS * count
        if end > len(data):
            break                       # a run that was cut off mid record
        steps.append((number, count, data[pos:end]))
        pos = end
    return steps


def floats(blob, count):
    return [struct.unpack_from("<32f", blob, 4 * WORDS * i) for i in range(count)]


def check(path, min_steps=2500, min_cars=8):
    steps = load(path)
    problems = []
    if len(steps) < min_steps:
        problems.append(f"only {len(steps)} physics steps (need {min_steps})")
    if not steps:
        return problems, {}
    cars = max(count for _, count, _ in steps)
    if cars < min_cars:
        problems.append(f"at most {cars} bodies in the world (need {min_cars})")
    nonfinite = 0
    for _, count, blob in steps:
        for body in floats(blob, count):
            for index in (*range(0, 26), 28, 29, 30, 31):
                # words 0-25 and 28-31 are floats (the state and group words are integers)
                if not math.isfinite(body[index]):
                    nonfinite += 1
    if nonfinite:
        problems.append(f"{nonfinite} words are NaN or infinite")
    # the bodies of the first step, by index in the list: they must have left the grid
    first = floats(steps[0][2], steps[0][1])
    last = floats(steps[-1][2], steps[-1][1])
    moved = sum(1 for a, b in zip(first, last) if math.dist(a[12:15], b[12:15]) > 5.0)
    if moved < min(min_cars, len(first)) - 1:
        problems.append(f"only {moved} bodies moved more than 5 units")
    return problems, {"steps": len(steps), "most bodies": cars, "moved": moved, "nonfinite": nonfinite}


def compare(path_a, path_b):
    a, b = load(path_a), load(path_b)
    shared = min(len(a), len(b))
    for i in range(shared):
        if a[i] != b[i]:
            return i, shared, len(a), len(b)
    return None, shared, len(a), len(b)


def counts(path):
    """Read a counts file (FO2_CALL_COUNTS): "<address> <count>" lines and a final "end <n>". Returns (rows, problems)."""
    rows, end = [], None
    for line in open(path):
        parts = line.split()
        if len(parts) == 2 and parts[0] == "end":
            end = int(parts[1])
        elif len(parts) == 2:
            rows.append((parts[0], int(parts[1])))
    problems = []
    if end is None:
        problems.append("the counts file is incomplete (no end line)")
    elif end != len(rows):
        problems.append(f"the end line says {end} functions, the file has {len(rows)}")
    if not any(count for _, count in rows):
        problems.append("no function was called at all")
    return rows, problems


def main(argv):
    if len(argv) >= 3 and argv[1] == "check":
        options = {"--min-steps": 2500, "--min-cars": 8}
        rest = argv[3:]
        for key in options:
            if key in rest:
                options[key] = int(rest[rest.index(key) + 1])
        problems, stats = check(argv[2], options["--min-steps"], options["--min-cars"])
        print(" ".join(f"{k}={v}" for k, v in stats.items()))
        for problem in problems:
            print("FAIL:", problem)
        return 1 if problems else 0
    if len(argv) == 4 and argv[1] == "compare":
        first_diff, shared, na, nb = compare(argv[2], argv[3])
        if first_diff is None:
            print(f"identical over {shared} steps ({na} and {nb} steps in all)")
            return 0
        print(f"first difference at step {first_diff} of {shared} shared ({na} and {nb} steps in all)")
        return 1
    if len(argv) == 3 and argv[1] == "counts":
        rows, problems = counts(argv[2])
        called = sorted((c, a) for a, c in rows if c)
        for count, address in reversed(called):
            print(f"  0x{address} {count:>10,}")
        zeros = [a for a, c in rows if not c]
        print(f"{len(called)} of {len(rows)} readable functions were called by the game in this race")
        if zeros:
            print("not called (not a failure; some are reached only through another readable function, others not in a race):")
            print("  " + " ".join(f"0x{a}" for a in zeros))
        for problem in problems:
            print("FAIL:", problem)
        return 1 if problems else 0
    if len(argv) == 3 and argv[1] == "info":
        steps = load(argv[2])
        print(f"{len(steps)} steps, bodies {min(c for _, c, _ in steps)}..{max(c for _, c, _ in steps)}")
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
