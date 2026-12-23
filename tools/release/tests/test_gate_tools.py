"""gate_compare.py and gate_run.py (dev tools of the stable gate), on small synthetic trees."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

RELEASE = Path(__file__).resolve().parents[1]


def compare(a, b, names, crlf=None):
    cmd = [sys.executable, "-I", str(RELEASE / "gate_compare.py"), str(a), str(b), "--names", str(names)]
    if crlf:
        cmd += ["--crlf-list", str(crlf)]
    return subprocess.run(cmd, capture_output=True, text=True)


class Compare(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        for w in "ab":
            for sub, name, data in (("gen", "f.c", b"x\n"), ("include", "h.h", b"h\n"),
                                    ("gen", "lift_stats.json", b'{"seconds": 1, "n": 2}')):
                p = self.root / w / "build" / sub / name
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(data)

    def test_identical_and_seconds(self):
        (self.root / "b/build/gen/lift_stats.json").write_bytes(b'{"seconds": 9, "n": 2}')
        r = compare(self.root / "a", self.root / "b", self.root / "n")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("identical 2, crlf 0, stats 1, unexplained 0", r.stdout)

    def test_other_json_field_differs(self):
        (self.root / "b/build/gen/lift_stats.json").write_bytes(b'{"seconds": 9, "n": 3}')
        self.assertEqual(compare(self.root / "a", self.root / "b", self.root / "n").returncode, 1)

    def test_crlf_only_when_listed(self):
        (self.root / "b/build/include/h.h").write_bytes(b"h\r\n")
        r = compare(self.root / "a", self.root / "b", self.root / "n")
        self.assertEqual(r.returncode, 1)
        listed = self.root / "crlf.txt"
        listed.write_text("# comment\ninclude/*.h\n")
        r = compare(self.root / "a", self.root / "b", self.root / "n", listed)
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("crlf 1", r.stdout)

    def test_missing_file_and_content_difference(self):
        (self.root / "b/build/gen/f.c").write_bytes(b"y\n")
        (self.root / "b/build/gen/extra.c").write_bytes(b"")
        r = compare(self.root / "a", self.root / "b", self.root / "n")
        self.assertEqual(r.returncode, 1)
        self.assertIn("unexplained 1", r.stdout)
        self.assertIn("only_in_b 1", r.stdout)
        # names go to the file, not to stdout
        self.assertNotIn("f.c", r.stdout)
        self.assertIn("gen/f.c", (self.root / "n").read_text())


class Run(unittest.TestCase):
    def run_it(self, limit, *command):
        with tempfile.TemporaryDirectory() as tmp:
            result = Path(tmp) / "r.json"
            (Path(tmp) / "d").mkdir()
            (Path(tmp) / "d" / "f").write_bytes(b"x" * 100000)
            p = subprocess.run([sys.executable, "-I", str(RELEASE / "gate_run.py"), "--limit", str(limit),
                                "--result", str(result), "--disk", str(Path(tmp) / "d"), "--", *command])
            return p.returncode, json.loads(result.read_text())

    def test_exit_code_and_measures(self):
        code, r = self.run_it(30, sys.executable, "-c", "import sys; sys.exit(7)")
        self.assertEqual(code, 7)
        self.assertEqual(r["exit"], 7)
        self.assertGreaterEqual(r["peak_disk_bytes"], 100000)
        self.assertFalse(r["timed_out"])

    def test_peak_disk_by_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            a, b = Path(tmp) / "work", Path(tmp) / "install"
            a.mkdir()
            b.mkdir()
            (a / "f").write_bytes(b"x" * 300000)
            (b / "g").write_bytes(b"y" * 100000)
            result = Path(tmp) / "r.json"
            subprocess.run([sys.executable, "-I", str(RELEASE / "gate_run.py"), "--limit", "30", "--result", str(result),
                            "--disk", str(a), "--disk", str(b), "--", sys.executable, "-c", "pass"], check=True)
            r = json.loads(result.read_text())
        by = r["peak_disk_by_dir"]
        self.assertEqual([e["dir"] for e in by], [str(a), str(b)])
        self.assertGreaterEqual(by[0]["bytes"], 300000)
        self.assertGreaterEqual(by[1]["bytes"], 100000)
        self.assertLess(by[1]["bytes"], by[0]["bytes"])
        self.assertGreaterEqual(r["peak_disk_bytes"], by[0]["bytes"] + by[1]["bytes"])

    def test_time_limit_kills_the_group(self):
        code, r = self.run_it(2, "bash", "-c", "sleep 60 & sleep 60")
        self.assertEqual(code, 124)
        self.assertTrue(r["timed_out"])
        self.assertLess(r["seconds"], 20)


if __name__ == "__main__":
    unittest.main()
