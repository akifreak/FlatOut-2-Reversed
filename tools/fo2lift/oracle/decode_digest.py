#!/usr/bin/env python3
"""Write per-offset, per-decoder Capstone digests for a PE's file or mapped view."""

import argparse
from contextlib import ExitStack
import ctypes
import hashlib
import os
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import MAIN, REF, runtime_pins, sha256, write_json

import capstone
from capstone import x86
import pefile

WINDOW = 16
ROW = struct.Struct("<IIB")
INSTRUCTION = struct.Struct("<BIB")
INVALID = struct.Struct("<BQ")
MEMORY = struct.Struct("<HHHiq")


class Decoder:
    """Use the wheel's own ctypes declarations and reuse one native instruction."""

    def __init__(self, detail):
        self.md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        self.md.detail = detail
        self.lib = capstone._cs
        self.lib.cs_malloc.argtypes = (ctypes.c_size_t,)
        self.lib.cs_malloc.restype = ctypes.POINTER(capstone._cs_insn)
        self.lib.cs_disasm_iter.argtypes = (ctypes.c_size_t, ctypes.POINTER(ctypes.c_char_p),
                                            ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_uint64),
                                            ctypes.POINTER(capstone._cs_insn))
        self.lib.cs_disasm_iter.restype = ctypes.c_bool
        self.insn = self.lib.cs_malloc(self.md.csh)
        if not self.insn:
            raise MemoryError("cs_malloc failed")
        self.address = ctypes.c_uint64()
        self.remaining = ctypes.c_size_t()
        self.pointer = ctypes.c_char_p()
        self.decode = self.lib.cs_disasm_iter

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.lib.cs_free(self.insn, 1)

    def first(self, data, length, va):
        self.pointer.value = data
        self.remaining.value = length
        self.address.value = va
        if self.decode(self.md.csh, ctypes.byref(self.pointer), ctypes.byref(self.remaining),
                       ctypes.byref(self.address), self.insn):
            return self.insn.contents
        error = self.lib.cs_errno(self.md.csh)
        if error != capstone.CS_ERR_OK:
            raise capstone.CsError(error)
        return None


def record(insn, detail, length):
    if insn is None:
        return INVALID.pack(2, length) if length else b"\x00"
    mnemonic, op_str = insn.mnemonic, insn.op_str
    operands = insn.detail.contents.arch.x86 if detail else None
    result = bytearray(INSTRUCTION.pack(1, insn.address, insn.size))
    result += bytes(insn.bytes[:insn.size])
    result += struct.pack("<H", len(mnemonic)) + mnemonic
    result += struct.pack("<H", len(op_str)) + op_str
    result.append(operands.op_count if operands else 0)
    if operands:
        for i in range(operands.op_count):
            op = operands.operands[i]
            result.extend((op.type, op.size))
            if op.type == x86.X86_OP_REG:
                result += struct.pack("<H", op.reg)
            elif op.type == x86.X86_OP_IMM:
                result += struct.pack("<q", op.imm)
            elif op.type == x86.X86_OP_MEM:
                mem = op.mem
                result += MEMORY.pack(mem.segment, mem.base, mem.index, mem.scale, mem.disp)
            elif op.type != x86.X86_OP_INVALID:
                raise ValueError("Unexpected Capstone x86 operand kind")
    return bytes(result)


def code_windows(image, pcrecomp, views):
    sys.path.insert(0, str(pcrecomp / "tools/pe"))
    from pe_analyze import analyze_pe

    info = analyze_pe(str(image))
    data = {}
    if "file" in views:
        data["file"] = image.read_bytes()
    if "mapped" in views:
        with pefile.PE(str(image)) as pe:
            data["mapped"] = pe.get_memory_mapped_image()
    sections = [s for s in info.sections if s.is_code and s.name != ".bind" and s.raw_size > 0]
    endpoints = sorted({bound for s in sections for bound in (s.virtual_address, s.virtual_address + s.raw_size)})
    for first, last in zip(endpoints, endpoints[1:]):
        section = next((s for s in sections if s.virtual_address <= first < s.virtual_address + s.raw_size), None)
        if section is None:
            continue
        translation = section.raw_offset - section.virtual_address
        for rva in range(first, last):
            starts = {"file": rva + translation, "mapped": rva}
            yield info.image_base + rva, [(starts[view], data[view][starts[view]:starts[view] + WINDOW])
                                          for view in views]


def mode_records(decoder, code, va, records, detail):
    available = len(code)
    records.append(0 if detail else 1)
    sizes = ["-"] * WINDOW
    for length in range(1, available + 1):
        instruction = decoder.first(code, length, va)
        sizes[length - 1] = str(instruction.size if instruction is not None else 0)
        records.append(length)
        records += record(instruction, detail, length)
    return ",".join(sizes)


def run(image, pcrecomp, views, out):
    count = 0
    destinations = [out / f"{image.name}.{view}.tsv" for view in views]
    temporary = [path.with_suffix(".tmp") for path in destinations]
    with Decoder(True) as detail, Decoder(False) as probe, ExitStack() as stack:
        streams = [stack.enter_context(path.open("w", encoding="ascii", newline="\n")) for path in temporary]
        for va, windows in code_windows(image, pcrecomp, views):
            previous = None
            for stream, (offset, data) in zip(streams, windows, strict=True):
                if data != previous:
                    records = bytearray()
                    detail_sizes = mode_records(detail, data, va, records, True)
                    probe_sizes = mode_records(probe, data, va, records, False)
                    previous = data
                digest = hashlib.sha256(ROW.pack(offset, va, len(data)) + records).hexdigest()
                stream.write(f"{offset:08x}\t{va:08x}\t{len(data)}\t{digest}\t{detail_sizes}\t{probe_sizes}\n")
            count += 1
            if count % 500_000 == 0:
                print(f"{image.name}: {count} offsets", flush=True)
    for temp, path in zip(temporary, destinations, strict=True):
        temp.rename(path)
        print(f"{path.name}: {count} offsets {sha256(path)}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--main", type=Path, default=MAIN)
    parser.add_argument("--ref", type=Path, default=REF)
    parser.add_argument("--pcrecomp", type=Path)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--image", type=Path, action="append")
    parser.add_argument("--view", choices=("file", "mapped"), action="append")
    args = parser.parse_args()
    out = args.out or args.ref / "decode-digest"
    local = Path(r"Z:\tmp\opencode") if os.name == "nt" else Path("/tmp/opencode")
    if not out.resolve().is_relative_to(local.resolve()):
        parser.error("output must be inside /tmp/opencode")
    out.mkdir(parents=True)
    write_json(out / "runtime.json", runtime_pins())
    images = args.image or [
        args.main / "assets/FlatOut2/FlatOut2.exe",
        args.ref / "dll-prepare-module/d3dx9_30.dll",
    ]
    for image in images:
        run(image, args.pcrecomp or args.main / "build/pcrecomp", args.view or ("file", "mapped"), out)


if __name__ == "__main__":
    sys.exit(main())
