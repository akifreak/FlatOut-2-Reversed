import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from capture_simd import capture_calls, run_staged, verify_and_publish
from common import sha256


class Emitter:
    def handles(self, instruction):
        return instruction != "ordinary"

    def emit(self, instruction):
        if instruction == "invalid":
            raise ValueError("synthetic instruction error")
        return "line"


class Lifter:
    def __init__(self):
        self._simd = Emitter()

    def lift_function(self, function):
        return [self._simd.emit(i) for i in function.instructions if self._simd.handles(i)]


class CaptureTests(unittest.TestCase):
    def test_only_emission_within_lift_function_counts(self):
        lift = Lifter()
        original = Lifter.lift_function
        with capture_calls(Lifter) as seen:
            self.assertEqual(lift._simd.emit("outside"), "line")
            self.assertEqual(lift.lift_function(SimpleNamespace(address=1, instructions=["ordinary"])), [])
            self.assertEqual(lift.lift_function(SimpleNamespace(address=2, instructions=["sse", "sse"])),
                             ["line", "line"])
            with self.assertRaisesRegex(ValueError, "synthetic instruction error"):
                lift.lift_function(SimpleNamespace(address=3, instructions=["invalid"]))
            self.assertNotIn("emit", vars(lift._simd))
            self.assertEqual(seen, {2, 3})
        self.assertIs(Lifter.lift_function, original)

    def test_scoped_wrapper_reaches_the_staged_cli(self):
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            script = root / "scripts/run_lift.py"
            script.parent.mkdir()
            (root / "config").mkdir()
            (root / "config/check.txt").write_text("staged", encoding="ascii")
            script.write_text(
                "import os, sys\n"
                "from pathlib import Path\n"
                "from types import SimpleNamespace\n"
                "from lift32 import Lifter\n"
                "assert __name__ == '__main__'\n"
                "assert sys.argv[1:4] == ['lift', 'test.dll', 'catalog.json']\n"
                "assert sys.argv[5:] == ['--prefix', 'd3dx_']\n"
                "assert Path(os.environ['PCRECOMP']).name == 'pcrecomp'\n"
                "assert (Path(__file__).parent.parent / 'config/check.txt').read_text() == 'staged'\n"
                "assert Lifter().lift_function(SimpleNamespace(address=5, instructions=['sse'])) == ['line']\n",
                encoding="ascii")
            with patch.dict(sys.modules, {"lift32": SimpleNamespace(Lifter=Lifter)}):
                addresses = run_staged(script, root / "pcrecomp", Path("test.dll"),
                                       Path("catalog.json"), root / "gen", "d3dx_")
            self.assertEqual(addresses, {5})

    def test_publish_only_identical_lift_and_keep_other_module(self):
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "pins.json").write_text("{}", encoding="ascii")
            digest = sha256(root / "pins.json")
            target = root / "simd-functions"

            for module, prefix in (("exe", ""), ("dll", "d3dx_")):
                reference = root / f"{module}-lift"
                candidate = root / f"{module}-candidate"
                reference.mkdir()
                candidate.mkdir()
                c_file = f"{prefix}recomp_0000.c"
                stats = f"{prefix}lift_stats.json"
                (reference / c_file).write_bytes(b"synthetic lift")
                (candidate / c_file).write_bytes(b"different lift")
                (reference / stats).write_bytes(b'{"seconds": 1}')
                (candidate / stats).write_bytes(b'{"seconds": 9}')
                self.assertFalse(verify_and_publish(root, candidate, module, {5}, digest))
                self.assertFalse((target / f"{module}.json").exists())
                (candidate / c_file).write_bytes(b"synthetic lift")
                self.assertFalse(verify_and_publish(root, candidate, module, {5}, "wrong digest"))
                self.assertTrue(verify_and_publish(root, candidate, module, {5, 2}, digest))
                (candidate / "unexpected.c").touch()
                self.assertFalse(verify_and_publish(root, candidate, module, set(), digest))

            for module in ("exe", "dll"):
                self.assertEqual(json.loads((target / f"{module}.json").read_bytes()),
                                 {"addresses": [2, 5], "pins_sha256": digest})
            self.assertFalse((root / "simd-functions.tmp").exists())
