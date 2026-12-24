"""tools/release/sums_check.sh (sourced): name validation, exact membership, subset checks, on small files."""

import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

LIB = Path(__file__).resolve().parents[1] / "sums_check.sh"
A, B = "a.bin", "b.bin"


def h(data):
    return hashlib.sha256(data).hexdigest()


def lib(script, *args):
    return subprocess.run([shutil.which("bash"), "-c", f'source "{LIB}"; {script}', "_", *args],
                          capture_output=True, text=True)


class SumsCheck(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.d = Path(self.tmp.name)
        (self.d / A).write_bytes(b"aaa")
        (self.d / B).write_bytes(b"bbb")
        self.sums = self.d.parent / (self.d.name + ".SHA256SUMS")
        self.addCleanup(lambda: self.sums.unlink(missing_ok=True))
        self.sums.write_text(f"{h(b'aaa')}  {A}\n{h(b'bbb')}  {B}\n")

    def test_valid(self):
        self.assertEqual(lib('sums_validate "$1"', str(self.sums)).returncode, 0)
        r = lib('sums_names "$1"', str(self.sums))
        self.assertEqual(r.stdout.split(), [A, B])

    def test_invalid_files(self):
        good = f"{h(b'aaa')}  {A}\n"
        for text in ("", good.rstrip("\n"), good + "\n", good.replace("  ", " "), good.replace("\n", "\r\n"),
                     good + f"{h(b'bbb')}  ../b.bin\n", good + f"{h(b'bbb')}  sub/b.bin\n",
                     good + f"{h(b'bbb')}  -rf\n", good + f"{h(b'bbb')}  .hidden\n", good + f"{h(b'bbb')}  a b\n",
                     good + f"{h(b'bbb').upper()}  b\n", good + f"{h(b'aaa')}  {A}\n", good + "garbage\n",
                     good + f"{h(b'bbb')}  a..b\n"):
            self.sums.write_text(text)
            self.assertEqual(lib('sums_validate "$1"', str(self.sums)).returncode, 1, repr(text))
        self.assertEqual(lib('sums_validate "$1"', str(self.d / "missing")).returncode, 1)

    def test_expect_exact(self):
        self.assertEqual(lib('sums_expect_exact "$@"', str(self.sums), A, B).returncode, 0)
        self.assertEqual(lib('sums_expect_exact "$@"', str(self.sums), B, A).returncode, 0)
        self.assertEqual(lib('sums_expect_exact "$@"', str(self.sums), A).returncode, 1)
        self.assertEqual(lib('sums_expect_exact "$@"', str(self.sums), A, B, "c.bin").returncode, 1)

    def test_line_and_extract(self):
        self.assertEqual(lib('sums_line "$@"', str(self.sums), B).stdout.strip(), h(b"bbb"))
        self.assertEqual(lib('sums_line "$@"', str(self.sums), "c.bin").returncode, 1)
        out = self.d / "subset"
        self.assertEqual(lib('sums_extract "$1" "$2" "$3"', str(self.sums), str(out), B).returncode, 0)
        self.assertEqual(out.read_text(), f"{h(b'bbb')}  {B}\n")

    def test_check_dir_subset(self):
        r = lib('sums_check_dir "$1" "$2" "$3"', str(self.sums), str(self.d), A)
        self.assertEqual(r.returncode, 0, r.stderr)
        (self.d / B).write_bytes(b"changed")
        self.assertEqual(lib('sums_check_dir "$1" "$2" "$3"', str(self.sums), str(self.d), A).returncode, 0)
        self.assertEqual(lib('sums_check_dir "$1" "$2" "$3"', str(self.sums), str(self.d), B).returncode, 1)
        # a name that is not listed, a link, a missing file
        self.assertEqual(lib('sums_check_dir "$1" "$2" "$3"', str(self.sums), str(self.d), "c.bin").returncode, 1)
        (self.d / A).unlink()
        (self.d / A).symlink_to(self.d / B)
        self.assertEqual(lib('sums_check_dir "$1" "$2" "$3"', str(self.sums), str(self.d), A).returncode, 1)

    def test_hostile_names_never_reach_sha256sum(self):
        # a name that would escape the directory is refused by validation, before anything is read
        self.sums.write_text(f"{h(b'aaa')}  ../{A}\n")
        r = lib('sums_check_dir "$1" "$2" "$3"', str(self.sums), str(self.d), "../" + A)
        self.assertEqual(r.returncode, 1)


if __name__ == "__main__":
    unittest.main()
