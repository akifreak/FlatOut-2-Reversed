#!/usr/bin/env python3
"""Source patches on the lifted C of FlatOut2.exe (build/gen/recomp_*.c), applied by lift.sh right after the lift.

    lift_patches.py [--dry-run] <patch list> <gen dir> [<header out>]

The lifter writes each x86 instruction as C with the instruction's address in a comment ("/* 0x0045DA4C: lea eax, ...
*/"). A patch changes the C of chosen instructions, wherever the lifter emitted them (an instruction can be part of
several lifted functions). The machine code itself is not touched: control flow stays the lifter's.

Patch list lines (fields separated by " | ", "#" starts a comment line):

    set | NAME | value                     a constant; {NAME} or {expression} in later fields is replaced by its value
                                           (hex with a u suffix in C text, decimal below 0x10000); {{ and }} are
                                           literal braces
    at  | VA | old | new [| comment]       in the code (not the comments) of instruction VA, the text old (exactly once
                                           per copy of the instruction) becomes new
    re  | VA1-VA2 | regex | repl | count [| comment]
                                           in the code of every instruction from VA1 up to VA2 (exclusive), regex ->
                                           repl; count is the number of instructions it must change (in every
                                           lifted copy of each)
    add | VA | code [| comment]            code is inserted after the C of instruction VA (its annotated line)

The code of an instruction is the lines from the previous annotated line (exclusive) to the next one (exclusive):
the lifter puts flag updates before or after the annotated line. A patch that finds its text not exactly where it
expects stops the lift with an error. Lines a patch changed end in "/* lift patch */".

<header out>: a C header with every constant as a #define (FO2P_<NAME>), for the runtime.
"""
import os
import re
import sys

ANNOT = re.compile(r"/\* 0x([0-9A-F]{8}): ")
MARK = " /* lift patch */"


def fmt(v):
    return f"0x{v:08X}u" if v >= 0x10000 else str(v)


def expand(text, consts, c=True):
    def sub(m):
        v = eval(m.group(1), {}, dict(consts))  # noqa: S307 - our own patch list
        return fmt(v) if c else str(v)
    text = text.replace("{{", "\x01").replace("}}", "\x02")
    return re.sub(r"\{([^{}]+)\}", sub, text).replace("\x01", "{").replace("\x02", "}")


def parse(path):
    consts, patches = {}, []
    for n, raw in enumerate(open(path), 1):
        line = raw.rstrip("\n")
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        f = [x.strip() for x in line.split(" | ")]
        kind = f[0]
        try:
            if kind == "set":
                consts[f[1]] = eval(expand(f[2], consts, c=False), {}, dict(consts))  # noqa: S307
            elif kind == "at":
                patches.append(dict(kind="at", line=n, lo=int(f[1], 16), hi=int(f[1], 16) + 1,
                                    old=expand(f[2], consts), new=expand(f[3], consts)))
            elif kind == "re":
                lo, hi = (int(x, 16) for x in f[1].split("-"))
                patches.append(dict(kind="re", line=n, lo=lo, hi=hi, rx=re.compile(expand(f[2], consts)),
                                    new=expand(f[3], consts), count=int(f[4])))
            elif kind == "add":
                patches.append(dict(kind="add", line=n, lo=int(f[1], 16), hi=int(f[1], 16) + 1,
                                    new=expand(f[2], consts)))
            else:
                raise ValueError(f"unknown kind {kind!r}")
        except (IndexError, ValueError) as ex:
            sys.exit(f"{path}:{n}: {ex}")
    return consts, patches


def split_code(line):
    """[(is_code, text)] segments of a C line: code and /* */ comments."""
    out, i = [], 0
    while i < len(line):
        j = line.find("/*", i)
        if j < 0:
            out.append((True, line[i:]))
            break
        if j > i:
            out.append((True, line[i:j]))
        k = line.find("*/", j + 2)
        k = len(line) if k < 0 else k + 2
        out.append((False, line[j:k]))
        i = k
    return out


def code_count(line, old):
    return sum(t.count(old) for c, t in split_code(line) if c)


def code_replace(line, old, new):
    return "".join(t.replace(old, new) if c else t for c, t in split_code(line))


def code_resub(line, rx, new):
    total = 0
    parts = []
    for c, t in split_code(line):
        if c:
            t, k = rx.subn(new, t)
            total += k
        parts.append(t)
    return "".join(parts), total


def mark(line):
    return line if line.endswith(MARK) else line + MARK


def main():
    args = sys.argv[1:]
    dry = args[:1] == ["--dry-run"]
    args = args[1:] if dry else args
    plist, gen = args[0], args[1]
    header = args[2] if len(args) > 2 and not dry else None
    consts, patches = parse(plist)
    files = sorted(f for f in os.listdir(gen) if f.startswith("recomp_") and f.endswith(".c"))
    lo = min(p["lo"] for p in patches) if patches else 0
    hi = max(p["hi"] for p in patches) if patches else 0
    hits = {p["line"]: 0 for p in patches}
    errors = []
    for fn in files:
        path = os.path.join(gen, fn)
        lines = open(path, newline="\n").read().split("\n")
        ann = []  # (index, va)
        for i, l in enumerate(lines):
            m = ANNOT.search(l)
            if m:
                ann.append((i, int(m.group(1), 16)))
        if not any(lo <= va < hi for _, va in ann):
            continue
        changed = False
        inserts = []
        # scope of annotation k: (prev annotated index + 1) .. (next annotated index - 1), plus its own line
        for k, (i, va) in enumerate(ann):
            if not (lo <= va < hi):
                continue
            a = ann[k - 1][0] + 1 if k else i
            b = ann[k + 1][0] - 1 if k + 1 < len(ann) else i
            # a function boundary or label ends the scope
            for j in range(i - 1, a - 1, -1):
                if lines[j].startswith("void sub_") or lines[j].startswith("L_") or lines[j].startswith("}"):
                    a = j + 1
                    break
            for j in range(i + 1, b + 1):
                if lines[j].startswith("void sub_") or lines[j].startswith("L_") or lines[j].startswith("}") or not lines[j].strip():
                    b = j - 1
                    break
            scope = range(a, b + 1)
            for p in patches:
                if not (p["lo"] <= va < p["hi"]):
                    continue
                if p["kind"] == "at":
                    n = sum(code_count(lines[j], p["old"]) for j in scope)
                    if n != 1:
                        if n == 0 and sum(code_count(lines[j], p["new"]) for j in scope) and any(lines[j].endswith(MARK) for j in scope):
                            hits[p["line"]] += 1  # applied already
                            continue
                        errors.append(f"{fn}: 0x{va:08X} (patch line {p['line']}): {p['old']!r} found {n} times in\n    "
                                      + "\n    ".join(lines[j] for j in scope))
                        continue
                    for j in scope:
                        if code_count(lines[j], p["old"]):
                            lines[j] = mark(code_replace(lines[j], p["old"], p["new"]))
                    hits[p["line"]] += 1
                    changed = True
                elif p["kind"] == "re":
                    # each instruction's own annotated line plus the unannotated lines that follow it (cmp, test: the
                    # operands are there); per instruction: copies seen, copies changed
                    seen = p.setdefault("seen", {})
                    k_seen = seen.setdefault(va, [0, 0])
                    k_seen[0] += 1
                    hit = False
                    for j in [i] + [j for j in scope if j > i]:
                        new, n = code_resub(lines[j], p["rx"], p["new"])
                        if n:
                            lines[j] = mark(new)
                            hit = changed = True
                    if not hit and any(lines[j].endswith(MARK) and p["rx"].search(p["new"]) is None
                                       and p["new"].split("\\")[0].strip() in lines[j] for j in scope):
                        hit = True  # applied already
                    k_seen[1] += hit
                elif p["kind"] == "add":
                    inserts.append((i, "    " + p["new"] + MARK))
                    hits[p["line"]] += 1
                    changed = True
        for i, text in sorted(inserts, reverse=True):
            lines.insert(i + 1, text)
        if changed and not dry:
            with open(path, "w", newline="\n") as fh:
                fh.write("\n".join(lines))
    for p in patches:
        if p["kind"] == "re":
            seen = p.get("seen", {})
            done = sorted(va for va, (n, h) in seen.items() if h)
            partial = [f"0x{va:08X} ({h} of {n} copies)" for va, (n, h) in seen.items() if h and h != n]
            if len(done) != p["count"] or partial:
                errors.append(f"patch line {p['line']}: {p['rx'].pattern!r} changed {len(done)} instructions, expected"
                              f" {p['count']}: {', '.join(f'0x{va:08X}' for va in done)}"
                              + (f"; partly: {', '.join(partial)}" if partial else ""))
            hits[p["line"]] = sum(h for n, h in seen.values())
        elif not hits[p["line"]]:
            errors.append(f"patch line {p['line']}: instruction 0x{p['lo']:08X} not found in the lifted code")
    if errors:
        sys.exit("lift patches failed:\n" + "\n".join(errors))
    copies = sum(hits.values())
    print(f"lift patches: {len(patches)} applied ({copies} instruction copies)")
    if header:
        text = "/* Generated by tools/recomp/lift_patches.py from " + os.path.basename(plist) + ". */\n#pragma once\n"
        for k, v in consts.items():
            text += f"#define FO2P_{k} 0x{v:08X}u\n" if v >= 0x10000 else f"#define FO2P_{k} {v}u\n"
        if not os.path.exists(header) or open(header).read() != text:
            with open(header, "w") as fh:
                fh.write(text)


if __name__ == "__main__":
    main()
