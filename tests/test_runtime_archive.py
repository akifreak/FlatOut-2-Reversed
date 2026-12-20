"""Check the runtime archive build without a game install, Rust or third-party modules."""

import os
from pathlib import Path
import struct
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

    def test_utf16_lengths(self):
        # A non-BMP character takes two UTF-16 units. The next offset must
        # also include the terminating zero, which the length excludes.
        data = archive.encode_language(["A\U0001f3c1", "", "ö"])
        self.assertEqual(struct.unpack_from("<7I", data), (3, 28, 3, 36, 0, 38, 1))
        self.output.parent.mkdir()
        self.output.write_bytes(data)
        self.assertEqual(archive.read_language(self.output), ["A\U0001f3c1", "", "ö"])

    def test_incomplete_language_file(self):
        self.out.mkdir()
        for data in (b"", struct.pack("<I", 2), struct.pack("<III", 1, 0, 0),
                     struct.pack("<III", 1, 12, 4) + b"x\0"):
            with self.subTest(data=data):
                self.output.write_bytes(data)
                with self.assertRaisesRegex(ValueError, "fo2recomp.bfs"):
                    archive.language_file(self.output, archive.ENGLISH)
                self.assertEqual(self.output.read_bytes(), data)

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
