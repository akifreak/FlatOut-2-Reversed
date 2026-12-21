"""Synthetic window checks for the experimental catalog cache."""

from contextlib import redirect_stdout
import importlib.util
import io
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[3]
SCRIPTS = ROOT / "external/flatout2-portmaster/scripts"
PCRECOMP = ROOT / "external/pcrecomp"
spec = importlib.util.spec_from_file_location("dll_catalog", ROOT / "tools/recomp/dll_catalog.py")
dll_catalog = importlib.util.module_from_spec(spec)
with patch.object(sys, "path", [str(SCRIPTS), *sys.path]), patch.dict("os.environ", PCRECOMP=str(PCRECOMP)):
    spec.loader.exec_module(dll_catalog)


def section(va, offset, length, *, is_code=True):
    return SimpleNamespace(virtual_address=va, raw_offset=offset, raw_size=length, is_code=is_code, name=".text")


def describe(instructions):
    return [(i.address, i.size, i.mnemonic, i.op_str, i.bytes, i.get_branch_target(),
             i.get_mem_operand(), tuple(op.type for op in i.operands))
            for i in instructions]


class DecodeCacheTests(unittest.TestCase):
    BASE = 0x1000

    def assert_windows(self, data, sections, windows):
        old = dll_catalog.Disassembler(data, self.BASE, sections)
        new = dll_catalog.CachedDisassembler(data, self.BASE, sections)
        for offset, size in windows:
            with self.subTest(offset=offset, size=size):
                self.assertEqual(describe(new.disassemble_at(self.BASE + offset, size)),
                                 describe(old.disassemble_at(self.BASE + offset, size)))
        return new

    def test_overlapping_windows_and_truncations(self):
        # A relative call, a conditional jump, an indexed memory jump, an immediate push, and a return.
        data = bytes.fromhex("e802000000 7503 ff248d78563412 6878563412 c3") + bytes(32)
        windows = [(0, len(data)), (5, len(data) - 5)] + [(offset, length)
                   for offset in range(20) for length in range(1, 21)]
        cached = self.assert_windows(data, [section(0, 0, len(data))], windows)
        self.assertIn(self.BASE, cached.cache)

    def test_releasing_operands_only_changes_one_instruction(self):
        data = bytes.fromhex("e802000000") + bytes(16)
        sections = [section(0, 0, len(data))]
        cache = {}
        first = dll_catalog.CachedDisassembler(data, self.BASE, sections, cache)
        second = dll_catalog.CachedDisassembler(data, self.BASE, sections, cache)
        insn = next(first.disassemble_at(self.BASE, len(data)))
        insn.operands = None
        same_address = next(second.disassemble_at(self.BASE, len(data)))
        self.assertIsNone(insn.get_branch_target())
        self.assertEqual(same_address.get_branch_target(), self.BASE + 7)
        self.assertIs(insn.record, same_address.record)

    def test_invalid_full_window_is_cached(self):
        data = b"\x66" * 16
        cached = self.assert_windows(data, [section(0, 0, len(data))], [(0, 16), (0, 16), (0, 14)])
        self.assertIsNone(cached.cache[self.BASE])

    def test_cross_section_window_keeps_original_raw_view(self):
        section_a = b"\x90" * 29 + b"\xe8\x02\x00"
        section_b = b"\x90" * 16 + b"\xc3"
        data = section_a + b"\x00\x00\xc3" + section_b
        sections = [section(0, 0, len(section_a)), section(32, 35, len(section_b))]
        self.assert_windows(data, sections, [(32, 17), (0, 32), (0, 35), (29, 6), (0, 32)])

    def test_discovery_reuses_cache_with_another_seed_pass(self):
        # A prologue, jump to a common return, and a second entry with a call.
        data = bytes.fromhex("55 8bec eb05 e8fbffffff c3") + bytes(8192)
        sections = [section(0, 0, len(data))]
        plain = dll_catalog.Disassembler(data, self.BASE, sections)
        cached = dll_catalog.CachedDisassembler(data, self.BASE, sections)
        start, end = self.BASE, self.BASE + 11

        def summarize(functions):
            return {address: (f.end, f.size, f.entry_kind, f.is_thunk, f.calls_to, f.jump_targets,
                              [(b.start, b.end, b.successors, b.is_exit) for b in f.blocks.values()])
                    for address, f in functions.items()}

        with redirect_stdout(io.StringIO()):
            for seeds in ([start], [start, start + 5]):
                expected = plain.find_functions(start, end, seeds=seeds, release_operands=True)
                actual = cached.find_functions(start, end, seeds=seeds, release_operands=True)
                self.assertEqual(summarize(actual), summarize(expected))
        self.assertIn(start, cached.cache)


if __name__ == "__main__":
    unittest.main()
