"""Exercise the same-unit replacement cache with a tiny synthetic lift."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[2] / "tools/recomp/readable_guest.py"


class ReadableGuestTest(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.gen = Path(work.name)
        self.objects = self.gen / "objects"
        self.objects.mkdir()
        self.cache = self.objects / "readable"
        self.unit = self.gen / "recomp_0001.c"
        self.target = b"void sub_00520000(void) {\n    return;\n}\n"
        self.caller = b"void sub_00520001(void) {\n    sub_00520000();\n}\n"
        self.unit.write_bytes(self.target + self.caller)

    def prepare(self, *symbols, check=True):
        return subprocess.run([sys.executable, "-I", SCRIPT, self.gen, self.objects, *symbols],
                              capture_output=True, check=check)

    def test_move_and_disable(self):
        self.prepare("sub_00520000")
        copy = self.cache / self.unit.name
        self.assertEqual(self.unit.read_bytes(), self.target + self.caller)
        self.assertEqual(copy.read_bytes().strip(), self.caller.strip())
        os.utime(copy, (100, 100))
        self.prepare("sub_00520000")
        self.assertEqual(copy.stat().st_mtime, 100)
        obj = self.objects / "recomp_0001.o"
        obj.touch()
        self.unit.write_bytes(self.caller)
        other = self.gen / "recomp_0002.c"
        other.write_bytes(self.target.replace(b"\n", b"\r\n"))
        self.prepare("sub_00520000")
        self.assertFalse(copy.exists())
        self.assertFalse(obj.exists())
        self.assertFalse((self.cache / other.name).read_bytes().strip())
        self.prepare()
        self.assertEqual(list(self.cache.iterdir()), [])

    def test_failed_validation_preserves_cache(self):
        self.prepare("sub_00520000")
        copy = self.cache / self.unit.name
        original = copy.read_bytes()
        self.unit.write_bytes(self.target + b"// changed caller\n" + self.caller)
        result = self.prepare("sub_00520000", "sub_00520002", check=False)
        self.assertIn(b"Missing adapter", result.stderr)
        self.assertEqual(copy.read_bytes(), original)

    def test_changed_copy_invalidates_object(self):
        obj = self.objects / "recomp_0001.o"
        obj.touch()
        self.prepare("sub_00520000")
        self.assertFalse(obj.exists())
        obj.touch()
        self.prepare("sub_00520000")
        self.assertTrue(obj.exists())
        self.prepare("sub_00520001")
        self.assertFalse(obj.exists())
        self.assertEqual((self.cache / self.unit.name).read_bytes().strip(), self.target.strip())

    def test_missing_and_duplicate(self):
        result = self.prepare("sub_00520002", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"Missing adapter", result.stderr)
        self.unit.write_bytes(self.target * 2)
        result = self.prepare("sub_00520000", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"Duplicate adapter", result.stderr)


if __name__ == "__main__":
    unittest.main()
