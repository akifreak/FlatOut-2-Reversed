from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import compare_functions as comparer
from common import sha256

HEADER = (
    b"/* AUTO-GENERATED from test.exe by run_lift.py (pcrecomp lift32). DO NOT EDIT, DO NOT COMMIT. */\n"
    b'#define RECOMP_GENERATED_CODE\n#include "recomp_types.h"\n#include "recomp_funcs.h"\n'
    b"#include <math.h>\n#include <string.h>\n\n"
)


def definition(va, statement=b"    RECOMP_RETURN();"):
    return b"void sub_%08X(void) {\n\nL_%08X:\n%s\n\n}" % (va, va, statement)


def stub(va, reason, body):
    return b"/* %s */\nvoid sub_%08X(void) { %s }" % (reason, va, body)


class CompareTests(unittest.TestCase):
    def setUp(self):
        temporary = TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.reference = self.root / "ref"
        self.candidate = self.root / "candidate"
        for root, seconds in ((self.reference, 1), (self.candidate, 9)):
            (root / "exe-lift").mkdir(parents=True)
            (root / "pins.json").write_text("{}", encoding="ascii")
            for name in ("recomp_funcs.h", "recomp_dispatch.c", "recomp_imports.c"):
                (root / "exe-lift" / name).write_bytes(b"synthetic metadata")
            (root / "exe-lift/lift_stats.json").write_bytes(b'{"seconds": %d}' % seconds)

    def unit(self, root, *records, number=0, header=HEADER):
        path = root / "exe-lift" / f"recomp_{number:04d}.c"
        path.write_bytes(header + b"\n\n".join(records))
        return path

    def report(self, catalog, simd=(), detail_limit=10):
        output = StringIO()
        with redirect_stdout(output):
            status, details = comparer.report("exe", self.reference / "exe-lift",
                                              self.candidate / "exe-lift", set(catalog),
                                              set(simd), "", detail_limit)
        return status, details, output.getvalue()

    def test_one_line_and_multiline_records_keep_comments(self):
        excluded = stub(1, b"EXCLUDED: synthetic", b'RECOMP_UNIMPL(0x00000001u, "excluded: not code");')
        override = stub(2, b"OVERRIDE: synthetic", b"do_override();")
        failed = stub(3, b"LIFT FAILED: ValueError('synthetic')", b"synthetic_failure();")
        multi = b"/* synthetic name */\n" + definition(4)
        path = self.unit(self.reference, excluded, override, failed, multi)
        records, _ = comparer.parse_unit(path)
        self.assertEqual([r.text for r in records.values()], [excluded, override, failed, multi])
        self.assertEqual([r.position for r in records.values()], [0, 1, 2, 3])

    def test_differing_body_and_detail_lines(self):
        self.unit(self.reference, definition(1), definition(2))
        self.unit(self.candidate, definition(1), definition(2, b"    ;"))
        status, details, output = self.report({1, 2}, {2})
        self.assertEqual((status, details), (0, ["0x00000002 4\n"]))
        self.assertIn("SIMD: 1 reference; 0 identical, 1 different", output)
        self.assertIn("identical non-SIMD: 100.00%", output)
        self.assertIn("lift_stats.json: IDENTICAL", output)
        self.assertNotIn("0x", output)

    def test_missing_and_extra_report_counts_and_fail_catalog_check(self):
        self.unit(self.reference, definition(1), definition(2))
        self.unit(self.candidate, definition(1), definition(3))
        status, details, output = self.report({1, 2}, detail_limit=1)
        self.assertEqual((status, details), (1, ["0x00000002 1\n"]))
        self.assertIn("1 missing, 1 extra, 0 moved", output)
        self.assertIn("candidate: catalog coverage mismatch (1 missing, 1 extra)", output)

    def test_reordered_and_cross_unit_records_are_moved(self):
        self.unit(self.reference, definition(1), definition(2), definition(3))
        self.unit(self.candidate, definition(2), definition(1))
        self.unit(self.candidate, definition(3), number=1)
        status, _, output = self.report({1, 2, 3})
        self.assertEqual(status, 0)
        self.assertIn("0 identical, 0 different, 0 missing, 0 extra, 3 moved", output)

    def test_duplicate_within_unit_and_across_units(self):
        duplicated = self.unit(self.reference, definition(1), definition(1))
        with self.assertRaisesRegex(comparer.Malformed, r"recomp_0000.c:15: duplicate"):
            comparer.parse_unit(duplicated)
        self.unit(self.reference, definition(1))
        self.unit(self.reference, definition(1), number=1)
        with self.assertRaisesRegex(comparer.Malformed, r"recomp_0001.c:8: duplicate"):
            comparer.parse_tree(self.reference / "exe-lift", "")

    def test_unterminated_record_and_unknown_frame_line(self):
        path = self.unit(self.reference, definition(1)[:-1])
        with self.assertRaisesRegex(comparer.Malformed, r"recomp_0000.c:8: unterminated"):
            comparer.parse_unit(path)
        path = self.unit(self.reference, definition(1), header=b"unexpected input\n")
        with self.assertRaisesRegex(comparer.Malformed, r"recomp_0000.c:1: expected"):
            comparer.parse_unit(path)

    def test_frame_difference_preserves_function_identity(self):
        self.unit(self.reference, definition(1), header=HEADER + b"/* Functions 0 to 0 */\n\n")
        self.unit(self.candidate, definition(1), header=HEADER + b"/* Functions 0 to 1 */\n\n")
        status, details, output = self.report({1})
        self.assertEqual((status, details), (0, []))
        self.assertIn("unit frame mismatches: 1", output)
        self.assertIn("identical non-SIMD: 100.00%", output)

    def test_cli_writes_address_only_to_private_file_and_refuses_wrong_pins(self):
        self.unit(self.reference, definition(1))
        self.unit(self.candidate, definition(1, b"    ;"))
        (self.reference / "exe-data-pointer-rescue").mkdir()
        (self.reference / "exe-data-pointer-rescue/catalog.json").write_text(
            '{"functions": [{"address": 1}]}', encoding="ascii")
        (self.reference / "simd-functions").mkdir()
        simd = self.reference / "simd-functions/exe.json"
        simd.write_text(json.dumps({"pins_sha256": sha256(self.reference / "pins.json"), "addresses": []}),
                        encoding="ascii")
        detail = self.root / "detail.txt"
        args = ["compare_functions.py", "exe", str(self.candidate), "--detail", "1", "--detail-out", str(detail)]
        output = StringIO()
        with (patch.object(comparer, "REF", self.reference), patch.object(comparer, "WORK", self.root),
              patch.object(comparer, "matches_running_oracle", return_value=True), patch.object(sys, "argv", args),
              redirect_stdout(output)):
            self.assertEqual(comparer.main(), 0)
            self.assertEqual(detail.read_bytes(), b"0x00000001 4\n")
            self.assertNotIn("0x", output.getvalue())
            simd.write_text('{"pins_sha256": "wrong", "addresses": []}', encoding="ascii")
            self.assertEqual(comparer.main(), 2)
