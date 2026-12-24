"""synthesize_history ignores exactly the developer marker gen/lw.done (run: python3 -m unittest, no game data)."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import snapshot  # noqa: E402


class History(unittest.TestCase):
    def make(self, files):
        main = Path(tempfile.mkdtemp())
        for rel, data in files.items():
            path = main / "build" / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        out = Path(tempfile.mkdtemp())
        snapshot.synthesize_history(main, out)
        return {line.split(maxsplit=1)[1] for line in (out / "gen.sha").read_text().splitlines()}

    base = {"gen/recomp_0000.c": b"a", "include/fo2_lift_patches.h": b"b"}

    def test_marker_is_ignored(self):
        self.assertEqual(self.make({**self.base, "gen/lw.done": b""}), {"recomp_0000.c"})

    def test_everything_else_is_kept(self):
        self.assertEqual(self.make({**self.base, "gen/other.done": b""}), {"recomp_0000.c", "other.done"})
        self.assertEqual(self.make({**self.base, "gen/sub/lw.done": b""}), {"recomp_0000.c", "sub/lw.done"})
        self.assertEqual(self.make({**self.base, "include/lw.done": b""}), {"recomp_0000.c"})


if __name__ == "__main__":
    unittest.main()
