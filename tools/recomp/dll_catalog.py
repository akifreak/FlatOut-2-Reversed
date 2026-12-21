#!/usr/bin/env python3
"""Experimental cached DLL catalog, using the pinned Portmaster and pcrecomp tools."""

import argparse
import cProfile
from pathlib import Path
import signal
import subprocess
import sys
from time import monotonic
from typing import NamedTuple
from unittest.mock import patch

# run_lift adds the requested pcrecomp checkout to sys.path.
if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("dll", type=Path, help="already relocated DLL")
    parser.add_argument("work", type=Path, help="output directory containing reloc_seeds.json")
    parser.add_argument("--portmaster", type=Path, required=True, help="Portmaster checkout with the lift scripts")
    parser.add_argument("--profile", type=Path, help="write cProfile data for find_functions in the first pass")
    args = parser.parse_args()
    sys.path.insert(0, str(args.portmaster.resolve() / "scripts"))

import run_lift
from disasm32 import Disassembler, Instruction
from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_OP_REG


class MemoryOperand(NamedTuple):
    base: int
    index: int
    scale: int
    disp: int


class Operand(NamedTuple):
    """Only the operand fields used by the catalog, with no Capstone-owned buffers."""

    type: int
    reg: int = 0
    imm: int = 0
    mem: MemoryOperand | None = None


def decode_operand(operand):
    kind = operand.type
    if kind == X86_OP_REG:
        return Operand(kind, reg=operand.reg)
    if kind == X86_OP_IMM:
        return Operand(kind, imm=operand.imm)
    if kind == X86_OP_MEM:
        mem = operand.mem
        return Operand(kind, mem=MemoryOperand(mem.base, mem.index, mem.scale, mem.disp))
    return Operand(kind)


class DecodeRecord(NamedTuple):
    address: int
    size: int
    mnemonic: str
    op_str: str
    bytes: bytes
    operands: tuple
    end_address: int


class CatalogInstruction:
    """One block's mutable operand slot with immutable decoded data shared by VA."""

    __slots__ = ("record", "operands")

    def __init__(self, record):
        self.record = record
        self.operands = record.operands

    address = property(lambda self: self.record.address)
    size = property(lambda self: self.record.size)
    mnemonic = property(lambda self: self.record.mnemonic)
    op_str = property(lambda self: self.record.op_str)
    bytes = property(lambda self: self.record.bytes)
    end_address = property(lambda self: self.record.end_address)
    is_call = Instruction.is_call
    is_ret = Instruction.is_ret
    is_cond_jump = Instruction.is_cond_jump
    is_uncond_jump = Instruction.is_uncond_jump
    is_jump = Instruction.is_jump
    is_terminator = Instruction.is_terminator
    get_branch_target = Instruction.get_branch_target
    get_mem_operand = Instruction.get_mem_operand


_MISSING = object()
MAX_INSTRUCTION_BYTES = 15


class CachedDisassembler(Disassembler):
    def __init__(self, data, image_base, sections, cache=None, profile_path=None):
        super().__init__(data, image_base, sections)
        # A caller sharing this across passes must keep the raw image and sections fixed.
        self.cache = {} if cache is None else cache
        self.profile_path = profile_path
        ranges = sorted((start, end) for start, end, _ in self._code_sections)
        self.overlapping_sections = any(end > next_start for (_, end), (next_start, _) in zip(ranges, ranges[1:]))

    def disassemble_at(self, va, max_bytes=4096):
        bounds = self.code_section_bounds(va)
        end = va + max_bytes
        offset = self._va_to_offset(va)
        if self.overlapping_sections or bounds is None or end > bounds[1] or offset + max_bytes > len(self.pe_data):
            yield from super().disassemble_at(va, max_bytes)
            return

        get = self.cache.get
        while va + MAX_INSTRUCTION_BYTES <= end:
            record = get(va, _MISSING)
            if record is _MISSING:
                # With a full instruction's worth of bytes, this result is independent of the window end.
                data = self.pe_data[offset:offset + MAX_INSTRUCTION_BYTES]
                decoded = next(self.md.disasm(data, va, count=1), None)
                record = None if decoded is None else DecodeRecord(
                    va, decoded.size, sys.intern(decoded.mnemonic), decoded.op_str, bytes(decoded.bytes),
                    tuple(map(decode_operand, decoded.operands)), va + decoded.size)
                self.cache[va] = record
            if record is None:
                return
            yield CatalogInstruction(record)
            va = record.end_address
            offset += record.size

        # Preserve the oracle's treatment of truncated instructions at a window boundary.
        if va < end:
            yield from super().disassemble_at(va, end - va)

    def find_functions(self, *args, **kwargs):
        discover = super().find_functions
        if self.profile_path is None:
            functions = discover(*args, **kwargs)
        else:
            profile = cProfile.Profile(subcalls=False, builtins=False)
            try:
                functions = profile.runcall(discover, *args, **kwargs)
            finally:
                profile.dump_stats(str(self.profile_path))
        # run_lift.cmd_catalog serializes only block ranges and edges. Drop block instructions
        # before it builds the JSON document; discovery has finished using them.
        if kwargs.get("release_operands"):
            for function in functions.values():
                for block in function.blocks.values():
                    block.instructions.clear()
        return functions


def catalog_dll(exe, dll, work, scripts, profile_path):
    cache = {}
    previous_count = None

    def script(name, *args):
        return subprocess.check_output([sys.executable, "-I", "-B", scripts / name, *args], text=True)

    def cached(data, base, sections):
        return CachedDisassembler(data, base, sections, cache, profile_path)

    for number in range(1, 5):
        count = script("merge_seeds.py", work).strip().splitlines()[-1]
        if count == previous_count:
            break
        previous_count = count
        print(f"[*] catalog pass {number}, {count} seeds", flush=True)
        started = monotonic()
        with patch.object(run_lift, "Disassembler", cached):
            run_lift.cmd_catalog(str(dll), work / "seeds_all.json", work / "catalog.json")
        print(f"[*] pass {number} catalog elapsed {monotonic() - started:.1f} s, {len(cache)} cached addresses",
              flush=True)
        profile_path = None
        print(script("jump_table_seeds.py", dll, work / "catalog.json", work / "jumptable_seeds.json").strip(),
              flush=True)

    cache.clear()
    print(script("reachable_filter.py", exe, dll, work / "catalog.json", work / "catalog_reachable.json").strip(),
          flush=True)


if __name__ == "__main__":
    def interrupt(_signum, _frame):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, interrupt)
    catalog_dll(args.exe.resolve(), args.dll.resolve(), args.work.resolve(), args.portmaster.resolve() / "scripts",
                args.profile)
