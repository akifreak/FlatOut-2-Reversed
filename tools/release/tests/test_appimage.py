"""tools/release/appimage/build.sh and launcher_pins.txt.

Offline: the pins file is well formed and a mismatching or missing pin makes the build fail without running anything.
With FO2_APPIMAGE_TOOLS=<dir holding the pinned files named appimagetool and runtime> (default /tmp/opencode/appimg
files are not assumed), a real AppImage is built from a stand-in launcher and its magic bytes and its entry point
are checked; that also proves the recorded hashes are those of the pinned files."""

import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "tools/release/appimage/build.sh"
PINS = ROOT / "tools/release/launcher_pins.txt"
NAME = "FlatOut2Recomp-Launcher-x86_64.AppImage"


def pins():
    out = {}
    for line in PINS.read_text().splitlines():
        if line.strip() and not line.startswith("#"):
            name, digest, url = line.split()
            out[name] = (digest, url)
    return out


class Pins(unittest.TestCase):
    def test_pins_are_well_formed(self):
        p = pins()
        self.assertEqual(sorted(p), ["appimagetool", "runtime"])
        for digest, url in p.values():
            self.assertRegex(digest, r"^[0-9a-f]{64}$")
            self.assertRegex(url, r"^https://github\.com/AppImage/[A-Za-z0-9._-]+/releases/download/[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$")
            self.assertNotIn("continuous", url)   # a moving release would defeat the pin


class Build(unittest.TestCase):
    def setUp(self):
        base = Path("/tmp/opencode") if Path("/tmp/opencode").is_dir() else Path(tempfile.gettempdir())
        self.tmp = Path(tempfile.mkdtemp(prefix="appimage-test.", dir=base))
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        self.binary = self.tmp / "launcher"
        self.binary.write_text("#!/bin/sh\necho stand-in \"$@\"\n")
        self.binary.chmod(0o755)

    def build(self, out, cache, pins_file=PINS):
        env = dict(os.environ, FO2_APPIMAGE_CACHE=str(cache), FO2_LAUNCHER_PINS=str(pins_file))
        return subprocess.run(["bash", str(BUILD), str(self.binary), str(out)], capture_output=True, text=True, env=env)

    def test_hash_mismatch_fails_before_anything_runs(self):
        cache = self.tmp / "cache"
        cache.mkdir()
        marker = self.tmp / "ran"
        (cache / "appimagetool").write_text(f"#!/bin/sh\ntouch {marker}\n")
        (cache / "runtime").write_text("not the runtime")
        r = self.build(self.tmp / "out", cache)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("does not match its pinned SHA-256", r.stderr)
        self.assertFalse(marker.exists())
        self.assertFalse((self.tmp / "out" / NAME).exists())

    def test_runtime_mismatch_alone_fails(self):
        cache = self.tmp / "cache"
        cache.mkdir()
        tool = b"stand-in tool"
        (cache / "appimagetool").write_bytes(tool)
        (cache / "runtime").write_bytes(b"tampered runtime")
        pf = self.tmp / "pins.txt"
        pf.write_text(f"appimagetool {hashlib.sha256(tool).hexdigest()} https://example.invalid/t\n"
                      f"runtime {'0' * 64} https://example.invalid/r\n")
        r = self.build(self.tmp / "out", cache, pf)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("runtime does not match", r.stderr)

    def test_missing_pin_and_bad_arguments(self):
        pf = self.tmp / "pins.txt"
        pf.write_text("# nothing\n")
        r = self.build(self.tmp / "out", self.tmp / "cache", pf)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("no pin named", r.stderr)
        self.assertEqual(subprocess.run(["bash", str(BUILD)], capture_output=True).returncode, 2)

    def test_not_an_executable(self):
        self.binary.chmod(0o644)
        r = self.build(self.tmp / "out", self.tmp / "cache")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("not an executable file", r.stderr)

    def test_the_appdir_template(self):
        d = ROOT / "tools/release/appimage/AppDir"
        self.assertTrue(os.access(d / "AppRun", os.X_OK))
        self.assertIn("usr/bin/FlatOut2Recomp-Launcher", (d / "AppRun").read_text())
        desktop = (d / "flatout2recomp-launcher.desktop").read_text()
        self.assertIn("Exec=FlatOut2Recomp-Launcher\n", desktop)
        self.assertIn("Icon=flatout2recomp-launcher\n", desktop)
        self.assertEqual((d / "flatout2recomp-launcher.png").read_bytes()[:8], b"\x89PNG\r\n\x1a\n")

    @unittest.skipUnless(os.environ.get("FO2_APPIMAGE_TOOLS"), "FO2_APPIMAGE_TOOLS is not set")
    def test_real_build(self):
        src = Path(os.environ["FO2_APPIMAGE_TOOLS"])
        cache = self.tmp / "cache"
        cache.mkdir()
        for name in ("appimagetool", "runtime"):
            shutil.copy(src / name, cache / name)
        r = self.build(self.tmp / "out", cache)
        self.assertEqual(r.returncode, 0, r.stderr[-2000:])
        path = Path(r.stdout.strip().splitlines()[-1])
        self.assertEqual(path, (self.tmp / "out" / NAME).resolve())
        head = path.read_bytes()[:11]
        self.assertEqual(head[:4], b"\x7fELF")
        self.assertEqual(head[8:11], b"AI\x02")
        run = subprocess.run([str(path), "--appimage-extract-and-run", "--version"], capture_output=True, text=True,
                             env={"PATH": "/usr/bin:/bin", "HOME": str(self.tmp)})
        self.assertEqual(run.stdout.strip(), "stand-in --version", run.stderr)


if __name__ == "__main__":
    unittest.main()
