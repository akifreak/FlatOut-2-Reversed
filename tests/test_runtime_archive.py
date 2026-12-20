"""Check the runtime archive build without a game install, Rust or third-party modules."""

import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/recomp/data"))
import make_recomp_archive as archive


class ArchiveTest(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.game = Path(work.name) / "missing game"
        self.out = Path(work.name) / "runtime"
        self.output = self.out / "fo2recomp.bfs"

    def test_icons_only_and_unchanged_rebuild(self):
        with patch.object(archive.subprocess, "run", side_effect=AssertionError("unexpected build")):
            archive.publish_archive(self.game, self.out)
            self.assertEqual(self.output.read_bytes(), archive.PAD_ICONS.read_bytes())
            os.utime(self.output, (100, 100))
            archive.publish_archive(self.game, self.out)
            self.assertEqual(self.output.stat().st_mtime, 100)

    def test_interrupted_pack(self):
        self.out.mkdir()
        self.output.write_bytes(b"working archive")

        def fail(game, path):
            path.write_bytes(b"partial output")
            raise OSError("packing failed")

        with patch.object(archive, "build_archive", fail), self.assertRaisesRegex(OSError, "packing failed"):
            archive.publish_archive(self.game, self.out)
        self.assertEqual(self.output.read_bytes(), b"working archive")
        self.assertEqual(list(self.out.iterdir()), [self.output])
        archive.publish_archive(self.game, self.out)
        self.assertEqual(self.output.read_bytes(), archive.PAD_ICONS.read_bytes())


if __name__ == "__main__":
    unittest.main()
