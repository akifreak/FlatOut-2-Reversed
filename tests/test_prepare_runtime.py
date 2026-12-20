"""Exercise the runtime patch cache on tiny standalone source trees."""

import os
from pathlib import Path
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/recomp"))
from prepare_runtime import patch_program, prepare


@unittest.skipUnless(patch_program(), "requires GNU patch")
class RuntimePreparation(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        base = Path(work.name)
        self.port = base / "upstream"
        self.patches = base / "patches"
        self.out = base / "build/src"
        for directory in (self.port / "runtime", self.port / "third_party", self.patches):
            directory.mkdir(parents=True)
        self.source = self.port / "runtime/input.c"
        self.source.write_bytes(b"one\n")
        self.header = self.port / "third_party/header.h"
        self.header.write_bytes(b"header\n")
        self.output = self.out / "runtime/input.c"
        self.write_patch("01.patch", "one", "two")

    def write_patch(self, name, before, after):
        path = self.patches / name
        path.write_bytes(("--- a/runtime/input.c\n+++ b/runtime/input.c\n"
                          f"@@ -1 +1 @@\n-{before}\n+{after}\n").encode())
        return path

    def build(self):
        prepare(self.port, self.patches, self.out)

    def test_patch_changes_and_removals(self):
        second = self.write_patch("02.patch", "two", "three")
        self.build()
        self.assertEqual(self.output.read_bytes(), b"three\n")
        header = self.out / "third_party/header.h"
        os.utime(header, (100, 100))
        second.unlink()
        self.build()
        self.assertEqual(self.output.read_bytes(), b"two\n")
        self.assertEqual(header.stat().st_mtime, 100)
        patch = self.write_patch("01.patch", "one", "four")
        os.utime(patch, (100, 100))
        self.build()
        self.assertEqual(self.output.read_bytes(), b"four\n")
        self.assertEqual(self.source.read_bytes(), b"one\n")

    def test_failed_patch_keeps_previous_tree(self):
        self.build()
        key = (self.out / ".patched").read_bytes()
        self.write_patch("02.patch", "wrong", "three")
        with self.assertRaisesRegex(SystemExit, "02.patch"):
            self.build()
        self.assertEqual(self.output.read_bytes(), b"two\n")
        self.assertEqual((self.out / ".patched").read_bytes(), key)
        self.assertFalse(list(self.out.rglob("*.rej")))

    def test_upstream_change_and_unrelated_lifter_patch(self):
        self.build()
        stamp = self.out / ".patched"
        os.utime(stamp, (100, 100))
        (self.patches / "pcrecomp").mkdir()
        (self.patches / "pcrecomp/01.patch").write_bytes(b"unrelated")
        self.build()
        self.assertEqual(stamp.stat().st_mtime, 100)
        self.header.write_bytes(b"new header\n")
        os.utime(self.header, (100, 100))
        self.build()
        self.assertEqual((self.out / "third_party/header.h").read_bytes(), b"new header\n")


if __name__ == "__main__":
    unittest.main()
