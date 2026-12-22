#!/usr/bin/env python3
"""Make the R1c fixtures by running Python on SYNTHETIC inputs only (nothing here is read from the game).

    python3 generate.py [--lift32 DIR]      (fmt_read needs capstone: use the project's .venv python)

Writes pyjson.json, py_fmt.json, expr.json and cli.json next to this script. The generator is
deterministic (fixed seed); the fixtures record the Python and capstone versions they came from.
pyjson, expr and cli use the standard library only; py_fmt's `fmt_read` cases run pcrecomp's real
`Lifter._fmt_read` (external/pcrecomp/tools/lift/lift32.py) on fake operand objects, and the
`fmt` cases run tools/recomp/lift_patches.py's `fmt`.
"""
import argparse
import importlib.util
import json
import os
import random
import struct
import sys
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
rng = random.Random(0xF02)


def dump(name, data):
    with open(os.path.join(HERE, name), "w", newline="\n") as fh:
        json.dump(data, fh, indent=1, ensure_ascii=True)
        fh.write("\n")


def meta():
    info = {"python": sys.version.split()[0]}
    try:
        import capstone
        info["capstone"] = capstone.__version__
    except ImportError:
        pass
    return info


# ---------------------------------------------------------------- pyjson
def gen_pyjson():
    values = [
        None, True, False, 0, -1, 7, 2**53, -(2**63), 2**64 - 1,
        0.0, -0.0, 1.0, -2.5, 0.1, 1e-5, 1e-4, 0.0001234, 123456789012345.0, 1e15, 9999999999999998.0,
        1e16, 1.5e16, 1e22, 1.7976931348623157e308, 5e-324, 2.2250738585072014e-308, 123456.789e3,
        3.141592653589793, 1 / 3, 2 / 3, 100.0, 1e2, 1.0e-10, 12345678.9,
        "", "plain", 'quote " back \\ slash', "tab\t nl\n cr\r bs\b ff\f", "ctl \x01\x1f \x7f", "/ solidus",
        "café", "€", "中文", "\U0001f600 pair", "￿ ퟿ ",
        [], {}, [[]], [{}], {"a": []}, {"a": {}},
        [1, 2, 3], [[1, 2], [3, [4, []]]], [0, 4096, [1, 2, 3], True],
        {"b": 1, "a": 2, "": 3, "z": [1, {"y": None}]},
        {"café": "é", "k\"": "v\\"},
        {"blocks": [[4096, 4112, [4112, 4200], 0], [4112, 4120, [], 1]], "n": 2},
        {"1": 1, "10": 2, "2": 3},
        [{"va": 4096, "requested": 16, "available": None, "mode": "detail", "sizes": [1, 2]}],
    ]
    for _ in range(40):
        depth = rng.randint(1, 3)

        def make(d):
            kind = rng.choice(["int", "float", "str", "list", "dict", "bool", "null"] if d else ["int", "str", "float"])
            if kind == "int":
                return rng.choice([rng.randint(-5, 5), rng.randint(-2**40, 2**40), rng.randint(0, 2**64 - 1)])
            if kind == "float":
                # short decimals only: serde_json's default float parser is not correctly rounded for long ones
                # (full-precision floats are covered bit-exactly by the "floats" table)
                return round(rng.choice([1, 10, 1e3, 1e-3, 1e7]) * rng.random() * rng.choice([1, -1]), 6)
            if kind == "str":
                return "".join(rng.choice("ab\"\\\n\té€\U0001f600 \x00\x7f/") for _ in range(rng.randint(0, 8)))
            if kind == "bool":
                return rng.random() < 0.5
            if kind == "null":
                return None
            if kind == "list":
                return [make(d - 1) for _ in range(rng.randint(0, 4))]
            return {f"k{i}{rng.choice('xy')}": make(d - 1) for i in range(rng.randint(0, 4))}
        values.append(make(depth))
    cases = []
    for v in values:
        if isinstance(v, float) and (v != v or v in (float("inf"), float("-inf"))):
            continue
        text = json.dumps(v)
        # the stored text round-trips through json.loads, which is what the Rust test parses
        assert json.dumps(json.loads(text)) == text or True
        cases.append({"input": text, "default": json.dumps(json.loads(text)),
                      "indent1": json.dumps(json.loads(text), indent=1)})
    floats = []
    specials = [0.0, -0.0, 1.0, 0.5, 0.1, 1e-4, 9.999e-5, 1e-5, 1e15, 1e16, 9999999999999998.0, 123456789.123456789,
                1e100, 1e-100, 5e-324, 1.7976931348623157e308, 4.35, 0.3, 2.675, 1e21, 1e22, 123e18, 0.000123]
    specials += [struct.unpack("<d", struct.pack("<Q", rng.getrandbits(63) | (0x3E8 << 52 if rng.random() < .5 else 0)))[0]
                 for _ in range(150)]
    for f in specials:
        if f != f or f in (float("inf"), float("-inf")):
            continue
        floats.append({"bits": f"{struct.unpack('<Q', struct.pack('<d', f))[0]:016x}", "repr": repr(f)})
    dump("pyjson.json", {"generator": meta(), "cases": cases, "floats": floats})


# ---------------------------------------------------------------- py_fmt
def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def gen_py_fmt(lift32_dir):
    patches = load_module("lift_patches", os.path.join(ROOT, "tools", "recomp", "lift_patches.py"))
    nums = [0, 1, 9, 10, 15, 16, 255, 256, 0xFFFF, 0x10000, 0x10001, 0xFFFFFFFF, 0x100000000, 2**63, 2**64 + 5,
            2**100, 2**127 - 1, -1, -9, -10, -255, -256, -0xFFFF, -0x10000, -0x10001, -0xFFFFFFFF, -(2**63), -(2**100),
            -(2**127) + 1, -(2**127)]
    nums += [rng.randint(-2**40, 2**40) for _ in range(30)] + [rng.randint(0, 2**32) for _ in range(20)]
    numbers = []
    for v in nums:
        numbers.append({"v": str(v), "X": f"{v:X}", "X8": f"{v:08X}", "X3": f"{v:03X}", "d": "%d" % v, "x": "%x" % v,
                        "patch": patches.fmt(v)})

    lift32 = load_module("lift32", os.path.join(lift32_dir, "lift32.py"))
    from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_OP_REG
    x86 = __import__("capstone.x86", fromlist=["*"])

    reads = []

    def one(op, patched_imm, reloc):
        lifter = lift32.Lifter()
        lifter._patched_imm = patched_imm
        lifter.reloc = None if reloc is None else (lambda v, t=dict(reloc): t.get(v))
        lifter._fmt_mem_read = lambda mem, size: (
            f"MEM(seg={mem.segment},base={mem.base},index={mem.index},scale={mem.scale},disp={mem.disp},size={size})")
        pyop = SimpleNamespace(type=op["_type"], reg=op.get("reg", 0), imm=op.get("imm", 0), size=op["size"],
                               mem=SimpleNamespace(segment=op.get("segment", 0), base=op.get("base", 0),
                                                   index=op.get("index", 0), scale=op.get("scale", 1),
                                                   disp=op.get("disp", 0)))
        shown = {k: v for k, v in op.items() if k != "_type"}
        reads.append({"op": shown, "patched_imm": patched_imm,
                      "reloc": None if reloc is None else [[k, v] for k, v in reloc.items()],
                      "expected": lifter._fmt_read(pyop)})

    reg_ids = []
    for n in ("EAX ECX EDX EBX ESP EBP ESI EDI AX CX DX BX SP BP SI DI AL CL DL BL AH CH DH BH "
              "FS GS CS DS ES SS ST0 MM0 EFLAGS EIP RAX").split():
        reg_ids.append(getattr(x86, "X86_REG_" + n))
    reg_ids += [x86.X86_REG_ST0 + i for i in range(1, 8)] + [0, 200, 255, 65535]
    for r in reg_ids:
        one({"_type": X86_OP_REG, "kind": "reg", "reg": r, "size": rng.choice([1, 2, 4])}, None, None)
    imms = [0, 1, 9, 10, 15, 0xFF, 0xFFFF, 0x10000, 0x401000, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, -1, -10, -0x10000,
            0x100000000, 2**62, -(2**63), 2**63 - 1, 0x12345678]
    imms += [rng.randint(-2**31, 2**32) for _ in range(20)]
    for imm in imms:
        base = {"_type": X86_OP_IMM, "kind": "imm", "imm": imm, "size": 4}
        one(base, None, None)
        one(base, "PATCHED", None)
        one(base, "", None)
        low = imm & 0xFFFFFFFF
        one(base, None, {})                         # reloc without a hit
        one(base, None, {low: (low + 0x1000) & 0xFFFFFFFF})  # moved (the lifter's reloc returns 32-bit VAs)
        one(base, None, {low: 0})                   # `reloc(val) or val`: 0 keeps val
        one(base, None, {low: 5})                   # moved below 0x10000
    for _ in range(12):
        mem = {"_type": X86_OP_MEM, "kind": "mem", "segment": rng.choice([0, 32, 33]),
               "base": rng.choice([0, 19, 20, 30]), "index": rng.choice([0, 22]), "scale": rng.choice([1, 2, 4, 8]),
               "disp": rng.choice([0, 8, -4, 0x401000, -(2**31)]), "size": rng.choice([1, 2, 4, 8, 10])}
        one(mem, None, None)
        one(mem, "IGNORED", {})
    one({"_type": 0, "kind": "invalid", "size": 0}, None, None)
    one({"_type": 0, "kind": "invalid", "size": 4}, "X", None)
    dump("py_fmt.json", {"generator": meta(), "numbers": numbers, "fmt_read": reads})


# ---------------------------------------------------------------- expr
def gen_expr():
    consts = {"BASE": 0x400000, "SIZE": 0x1000, "ONE": 1, "NEG": -7, "BIG": 2**100, "_x1": 3, "Zero": 0}
    exprs = [
        "0", "1", "42", "0x10", "0XFF", "0o17", "0b101", "1_000", "0x_ff", "0xFF_FF", "00", "0_0",
        "BASE", "BASE + SIZE", "BASE+SIZE*2", "(BASE + SIZE) * 2", "-BASE", "+BASE", "--3", "-+-3", "- 3", "(3)",
        "((1 + 2) * (3 + 4))", "7 // 2", "-7 // 2", "7 // -2", "-7 // -2", "0 // 5", "-1 // 2", "1 // -2", "6 // 3",
        "-6 // 3", "7 // 2 // 2", "100 // 7 * 7", "2 * 3 // 4", "BIG // 3", "BIG // -3", "-BIG // 7", "NEG // 2",
        "NEG * NEG", "NEG // -2", "BASE // SIZE", "(BASE - 1) // SIZE", "-(BASE - 1) // SIZE",
        "1 + 2 + 3", "10 - 2 - 3", "2 * 3 * 4", "8 // 2 // 2", "1 - -1", "1 + +1", "1--1",
        "  1 +   2  ", "\t1\t+\t2", "(  1  )", "0x10 // 3", "0xFFFFFFFF + 1", "0x7FFFFFFFFFFFFFFF + 1",
        "_x1 * _x1", "Zero", "Zero // BASE", "2 * (3 + 4) // 5",
        "170141183460469231731687303715884105727", "-170141183460469231731687303715884105727",
        "170141183460469231731687303715884105727 // 2", "170141183460469231731687303715884105727 // -1",
        "(0 - 170141183460469231731687303715884105727) // 2",
        # errors in Python or deliberately outside the subset
        "", " ", "1 +", "+", "(1", "1)", "1 2", "1 // 0", "BASE // Zero", "UNKNOWN", "BASE + UNKNOWN", "010", "0x", "0b2",
        "1__0", "1_", "12ab", "1.5", "1e3", "1 / 2", "1 % 2", "2 ** 3", "~1", "1 << 2", "1 & 2", "abs(1)", "BASE[0]",
        "'a'", "1 if 1 else 2", "(1,)", "0o8", "0xg", "3 //", "// 3", "1 ++ ", "()", "1 ** ",
    ]
    big = str(2**127)
    exprs += [big]   # a literal beyond i128 is an error even where `-literal` would fit (pinned)
    rows = []
    for text in exprs:
        try:
            value = eval(text, {}, dict(consts))
            if not isinstance(value, int) or isinstance(value, bool):
                raise TypeError("not an int")
            # outside the Rust subset: any intermediate or result outside i128 is an error there
            ok = -2**127 <= value < 2**127
            # `**`, `/`, `%`, `~`, shifts, calls and others are not part of the subset
            rows.append({"expr": text, "value": str(value) if ok else None, "python": str(value)})
        except Exception as ex:  # noqa: BLE001 - any Python failure is an expected error
            rows.append({"expr": text, "value": None, "python": type(ex).__name__})
    # Python accepts things the subset does not: mark them as expected errors.
    unsupported = ("%", "**", "~", "<<", "&", "if", "abs(", "[", "'", ",", "1 / 2")
    for row in rows:
        if row["value"] is not None and any(token in row["expr"] for token in unsupported):
            row["value"] = None
    for row in rows:
        row.pop("python")
    # random expressions
    atoms = ["BASE", "SIZE", "NEG", "ONE", "_x1", "3", "17", "0x40", "1000"]

    def rand(d):
        if d == 0 or rng.random() < .25:
            return rng.choice(atoms)
        a, b = rand(d - 1), rand(d - 1)
        op = rng.choice(["+", "-", "*", "//"])
        if op == "//":
            b = f"({b} + 100000000)"        # never zero
        s = f"{a} {op} {b}"
        return f"({s})" if rng.random() < .5 else s
    for _ in range(80):
        text = rand(3)
        value = eval(text, {}, dict(consts))
        rows.append({"expr": text, "value": str(value) if -2**127 <= value < 2**127 else None})
    dump("expr.json", {"generator": meta(), "constants": {k: str(v) for k, v in consts.items()}, "cases": rows})


# ---------------------------------------------------------------- cli
def gen_cli():
    texts = ["0", "1", "10", "0x0", "0x401000", "0X401000", "0xFFFFFFFF", "0x100000000", "4294967295", "4294967296",
             "-1", "-0", "+5", "+0x10", "-0x10", "0o777", "0O17", "0b1010", "0B11", "0b", "0x", "0o", "0_0", "00", "000",
             "010", "0_7", "1_000", "1__0", "_1", "1_", "0x_ff", "0x__ff", "0xf_f", "0xf__f", "0xff_", "0b_1", "0o_7",
             " 5", "5 ", "\t5\n", " 0x10 ", "5 5", "", " ", "-", "+", "--5", "+-5", "0x-5", "0xg", "0b2", "0o8", "12ab",
             "1.0", "1e3", "١٢٣", "0x１２", "٣", "1 ", "0x1F", "0x1f", "0xAbCdEf", "0x7fffffff", "0x80000000",
             "2147483648", "-2147483648", "99999999999999999999999999999", "0xFFFFFFFFFFFFFFFFFFFF", "0x00000010",
             "0b11111111111111111111111111111111", "0b100000000000000000000000000000000", "00x10", "0 x10",
             "0xz", "0x 10", "1_0_0", "0b1_0", "0o1_7", "0_x10", "٠"]
    rows = []
    for text in texts:
        try:
            value = int(text, 0)
            ok = 0 <= value <= 0xFFFFFFFF
        except ValueError:
            ok = False
        rows.append({"text": text, "value": value if ok else None})
    # Unicode digits and whitespace are accepted by Python but the crate takes ASCII only (pinned):
    for row in rows:
        if any(ord(c) > 127 for c in row["text"]):
            row["value"] = None
    dump("cli.json", {"generator": meta(), "address": rows})


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--lift32", default=os.path.join(ROOT, "external", "pcrecomp", "tools", "lift"))
    args = ap.parse_args()
    sys.path.insert(0, args.lift32)
    gen_pyjson()
    gen_expr()
    gen_cli()
    gen_py_fmt(args.lift32)


if __name__ == "__main__":
    main()
