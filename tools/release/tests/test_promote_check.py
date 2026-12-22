"""tools/release/promote_check.sh on a real nightly's assets and on tampered copies.

The assets (about 200 MB) are downloaded once from the public release URLs into a new, empty directory under
/tmp/opencode (generic User-Agent, nothing about the user). The tampered copies hard-link the originals and replace
only the file they change, so the originals are never touched. The tests are skipped when the download fails, when
FO2_PROMOTE_OFFLINE is set, or when the tools (jq, zstd, unzip) are missing; FO2_PROMOTE_ASSETS=<dir> uses an existing
download instead (read only)."""

import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest
import urllib.request

ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "tools/release/promote_check.sh"
TAG = "nightly-20261221-75c05ee5169e"
SHORT = "75c05ee5169e"
FIXED = ["fo2-kit-linux-x64.tar.zst", "fo2-kit-win-x64.zip", "fo2-kit-linux-x64-manifest.json",
         "fo2-kit-win-x64-manifest.json", "fo2-kit-linux-x64-LICENSES.txt", "fo2-kit-win-x64-LICENSES.txt",
         "ffmpeg-8.1.4.tar.xz", "ffmpeg-linux-x64-config.txt", "ffmpeg-win-x64-config.txt", "SHA256SUMS"]


def repo_slug():
    if os.environ.get("FO2_RELEASE_REPO"):
        return os.environ["FO2_RELEASE_REPO"]
    url = subprocess.run(["git", "-C", str(ROOT), "remote", "get-url", "origin"], capture_output=True, text=True).stdout
    m = re.search(r"github\.com[:/](.+?)(?:\.git)?\s*$", url)
    return m.group(1) if m else None


def full_sha():
    out = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--verify", SHORT + "^{commit}"],
                         capture_output=True, text=True)
    return out.stdout.strip() if out.returncode == 0 and len(out.stdout.strip()) == 40 else None


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


class PromoteCheck(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if os.environ.get("FO2_PROMOTE_OFFLINE"):
            raise unittest.SkipTest("FO2_PROMOTE_OFFLINE is set")
        for tool in ("jq", "zstd", "unzip", "tar", "sha256sum"):
            if shutil.which(tool) is None:
                raise unittest.SkipTest(f"{tool} is missing")
        cls.sha = full_sha()
        if cls.sha is None:
            raise unittest.SkipTest(f"commit {SHORT} is not in this checkout")
        base = Path("/tmp/opencode") if Path("/tmp/opencode").is_dir() else Path(tempfile.gettempdir())
        cls.scratch = Path(tempfile.mkdtemp(prefix="promote-check.", dir=base))
        cls.addClassCleanup(shutil.rmtree, cls.scratch, ignore_errors=True)
        given = os.environ.get("FO2_PROMOTE_ASSETS")
        if given:
            cls.assets = Path(given).resolve()
            return
        slug = repo_slug()
        if slug is None:
            raise unittest.SkipTest("no GitHub remote to download from")
        cls.assets = cls.scratch / "assets"
        cls.assets.mkdir()
        for name in FIXED:
            url = f"https://github.com/{slug}/releases/download/{TAG}/{name}"
            request = urllib.request.Request(url, headers={"User-Agent": "release-check"})
            try:
                with urllib.request.urlopen(request, timeout=120) as r, open(cls.assets / name, "wb") as f:
                    shutil.copyfileobj(r, f)
            except OSError as e:
                raise unittest.SkipTest(f"download of {name} failed: {e}")

    def variant(self):
        """A new directory of hard links to the originals; replace a file with `replace`, never edit in place."""
        d = Path(tempfile.mkdtemp(prefix="v.", dir=self.scratch))
        for p in self.assets.iterdir():
            os.link(p, d / p.name)
        return d

    @staticmethod
    def replace(path, data):
        tmp = path.with_name(path.name + ".new")
        tmp.write_bytes(data)
        os.replace(tmp, path)

    @staticmethod
    def resum(d, name):
        """Update SHA256SUMS for one changed file, so only the content checks can catch it."""
        sums = d / "SHA256SUMS"
        lines = []
        for line in sums.read_text().splitlines():
            _, _, fname = line.partition("  ")
            lines.append(f"{sha256(d / name)}  {fname}" if fname == name else line)
        PromoteCheck.replace(sums, ("\n".join(lines) + "\n").encode())

    def run_check(self, d, sha=None, tag=TAG):
        return subprocess.run(["bash", str(SCRIPT), str(d), tag, sha or self.sha], capture_output=True, text=True)

    def assertRejected(self, d, text, **kw):
        r = self.run_check(d, **kw)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn(text, r.stderr)

    def test_original_passes(self):
        r = self.run_check(self.assets)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn(f"SHA256SUMS digest {sha256(self.assets / 'SHA256SUMS')}", r.stdout)

    def test_wrong_commit(self):
        self.assertRejected(self.assets, "does not name commit", sha="0" * 40)

    def test_usage_errors(self):
        self.assertEqual(subprocess.run(["bash", str(SCRIPT)], capture_output=True).returncode, 2)
        self.assertEqual(self.run_check(self.assets, sha="75c05ee").returncode, 2)
        self.assertEqual(self.run_check(self.assets, tag="v0.1.0").returncode, 2)
        self.assertEqual(subprocess.run(["bash", str(SCRIPT), str(self.scratch / "nope"), TAG, self.sha],
                                        capture_output=True).returncode, 2)

    def test_extra_file(self):
        d = self.variant()
        (d / "notes.txt").write_text("x")
        self.assertRejected(d, "unexpected asset: notes.txt")

    def test_second_ffmpeg_archive(self):
        d = self.variant()
        (d / "ffmpeg-9.0.tar.xz").write_text("x")
        self.assertRejected(d, "second FFmpeg")

    def test_missing_file(self):
        d = self.variant()
        (d / "ffmpeg-win-x64-config.txt").unlink()
        self.assertRejected(d, "missing asset: ffmpeg-win-x64-config.txt")

    def test_missing_sums(self):
        d = self.variant()
        (d / "SHA256SUMS").unlink()
        self.assertRejected(d, "missing asset: SHA256SUMS")

    def test_subdirectory_and_symlink(self):
        d = self.variant()
        (d / "sub").mkdir()
        self.assertRejected(d, "not a regular file: sub")
        d = self.variant()
        (d / "ffmpeg-win-x64-config.txt").unlink()
        os.symlink(self.assets / "ffmpeg-win-x64-config.txt", d / "ffmpeg-win-x64-config.txt")
        self.assertRejected(d, "not a regular file: ffmpeg-win-x64-config.txt")

    def test_flipped_byte(self):
        d = self.variant()
        data = bytearray((d / "ffmpeg-linux-x64-config.txt").read_bytes())
        data[10] ^= 1
        self.replace(d / "ffmpeg-linux-x64-config.txt", bytes(data))
        self.assertRejected(d, "hash does not match")

    def test_sums_missing_a_line(self):
        d = self.variant()
        lines = (d / "SHA256SUMS").read_text().splitlines()
        self.replace(d / "SHA256SUMS", ("\n".join(lines[:-1]) + "\n").encode())
        self.assertRejected(d, "does not list exactly")

    def test_sums_with_an_extra_line(self):
        d = self.variant()
        text = (d / "SHA256SUMS").read_text() + f"{'0' * 64}  other.bin\n"
        self.replace(d / "SHA256SUMS", text.encode())
        self.assertRejected(d, "does not list exactly")

    def test_dry_run_manifest(self):
        d = self.variant()
        name = "fo2-kit-linux-x64-manifest.json"
        m = json.loads((d / name).read_bytes())
        m["dry_run"] = True
        self.replace(d / name, json.dumps(m).encode())
        self.resum(d, name)
        self.assertRejected(d, "dry_run")

    def test_manifest_other_commit(self):
        d = self.variant()
        name = "fo2-kit-win-x64-manifest.json"
        m = json.loads((d / name).read_bytes())
        m["git_commit"] = "2" * 40
        self.replace(d / name, json.dumps(m).encode())
        self.resum(d, name)
        self.assertRejected(d, name)

    def test_external_manifest_differs_from_archive(self):
        d = self.variant()
        name = "fo2-kit-linux-x64-manifest.json"
        self.replace(d / name, (d / name).read_bytes() + b"\n")  # still valid JSON, only the bytes differ
        self.resum(d, name)
        self.assertRejected(d, "manifest.json in the Linux archive differs")

    def test_external_licences_differ_from_archive(self):
        d = self.variant()
        name = "fo2-kit-win-x64-LICENSES.txt"
        self.replace(d / name, (d / name).read_bytes() + b"x")
        self.resum(d, name)
        self.assertRejected(d, "LICENSES.txt in the Windows archive differs")


if __name__ == "__main__":
    unittest.main()
