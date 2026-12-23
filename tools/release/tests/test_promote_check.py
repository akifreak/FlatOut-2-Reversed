"""tools/release/promote_check.sh on a synthetic release set and on tampered copies of it.

The synthetic set (SyntheticSet) is built in a temporary directory: small real archives, manifests, licences, a fake
ELF/AppImage and a fake PE launcher, no network. Every tampered copy replaces exactly one file or rule.
RealNightly downloads the public pre-launcher nightly (about 200 MB, generic User-Agent) once and checks that its
layout is now REJECTED because the launcher assets are missing; it is skipped when the download fails, when
FO2_PROMOTE_OFFLINE is set, or when tools are missing; FO2_PROMOTE_ASSETS=<dir> uses an existing download
(read only)."""

import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import unittest
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "tools/release/promote_check.sh"
TAG = "nightly-20261221-75c05ee5169e"
SHORT = "75c05ee5169e"
FIXED = ["fo2-kit-linux-x64.tar.zst", "fo2-kit-win-x64.zip", "fo2-kit-linux-x64-manifest.json",
         "fo2-kit-win-x64-manifest.json", "fo2-kit-linux-x64-LICENSES.txt", "fo2-kit-win-x64-LICENSES.txt",
         "ffmpeg-8.1.4.tar.xz", "ffmpeg-linux-x64-config.txt", "ffmpeg-win-x64-config.txt", "SHA256SUMS"]
EXE = "FlatOut2Recomp-Launcher-x86_64.exe"
APPIMAGE = "FlatOut2Recomp-Launcher-x86_64.AppImage"
SYN_SHA = "ab" * 20
SYN_TAG = "nightly-20261223-" + SYN_SHA[:12]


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


def fake_appimage(magic=b"AI\x02"):
    return b"\x7fELF" + b"\x02\x01\x01\x00" + magic + b"\x00" * 200


def fake_exe(machine=0x8664, mz=b"MZ", pe=b"PE\x00\x00", e_lfanew=0x80):
    dos = bytearray(mz + b"\x00" * 62)
    dos[60:64] = struct.pack("<I", e_lfanew)
    if e_lfanew > 4096:   # a pointer past the end of the file: no padding
        return bytes(dos) + b"\x00" * 200
    return bytes(dos) + b"\x00" * (e_lfanew - 64) + pe + struct.pack("<H", machine) + b"\x00" * 200


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def write_sums(d):
    names = sorted(p.name for p in d.iterdir() if p.name != "SHA256SUMS")
    (d / "SHA256SUMS").write_text("".join(f"{sha256(d / n)}  {n}\n" for n in names))


def build_set(d):
    """The expected set for SYN_SHA (eleven files and SHA256SUMS) in the new directory d."""
    d.mkdir()
    for platform in ("linux-x64", "win-x64"):
        manifest = json.dumps({"git_commit": SYN_SHA, "platform": platform, "dry_run": False}).encode()
        licences = f"licences of {platform}\n".encode()
        (d / f"fo2-kit-{platform}-manifest.json").write_bytes(manifest)
        (d / f"fo2-kit-{platform}-LICENSES.txt").write_bytes(licences)
        (d / f"ffmpeg-{platform}-config.txt").write_text(f"configure {platform}\n")
        member = d.parent / ("m-" + platform)
        member.mkdir()
        (member / "manifest.json").write_bytes(manifest)
        (member / "LICENSES.txt").write_bytes(licences)
        if platform == "linux-x64":
            subprocess.run(["tar", "--zstd", "-cf", str(d / "fo2-kit-linux-x64.tar.zst"), "-C", str(member),
                            "manifest.json", "LICENSES.txt"], check=True)
        else:
            with zipfile.ZipFile(d / "fo2-kit-win-x64.zip", "w") as z:
                z.write(member / "manifest.json", "manifest.json")
                z.write(member / "LICENSES.txt", "LICENSES.txt")
    (d / "ffmpeg-8.1.4.tar.xz").write_bytes(b"source archive")
    (d / EXE).write_bytes(fake_exe())
    (d / APPIMAGE).write_bytes(fake_appimage())
    write_sums(d)


def need_tools():
    for tool in ("jq", "zstd", "unzip", "tar", "sha256sum", "od"):
        if shutil.which(tool) is None:
            raise unittest.SkipTest(f"{tool} is missing")


def scratch_dir(cls):
    base = Path("/tmp/opencode") if Path("/tmp/opencode").is_dir() else Path(tempfile.gettempdir())
    cls.scratch = Path(tempfile.mkdtemp(prefix="promote-check.", dir=base))
    cls.addClassCleanup(shutil.rmtree, cls.scratch, ignore_errors=True)


def replace(path, data):
    tmp = path.with_name(path.name + ".new")
    tmp.write_bytes(data)
    os.replace(tmp, path)


class SyntheticSet(unittest.TestCase):
    sha = SYN_SHA

    @classmethod
    def setUpClass(cls):
        need_tools()
        scratch_dir(cls)
        cls.assets = cls.scratch / "assets"
        build_set(cls.assets)

    def variant(self):
        """A new copy of the set; tamper by replacing files, then call write_sums when only content should differ."""
        d = Path(tempfile.mkdtemp(prefix="v.", dir=self.scratch)) / "set"
        shutil.copytree(self.assets, d)
        return d

    def run_check(self, d, sha=None, tag=SYN_TAG):
        return subprocess.run(["bash", str(SCRIPT), str(d), tag, sha or self.sha], capture_output=True, text=True)

    def assertRejected(self, d, text, **kw):
        r = self.run_check(d, **kw)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn(text, r.stderr)

    def tampered(self, name, data):
        d = self.variant()
        replace(d / name, data)
        write_sums(d)
        return d

    def test_set_passes_and_reports_its_size(self):
        r = self.run_check(self.assets)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn(f"SHA256SUMS digest {sha256(self.assets / 'SHA256SUMS')}, assets 12", r.stdout)
        self.assertEqual(len(list(self.assets.iterdir())), 12)

    def test_wrong_commit(self):
        self.assertRejected(self.assets, "does not name commit", sha="0" * 40)

    def test_usage_errors(self):
        self.assertEqual(subprocess.run(["bash", str(SCRIPT)], capture_output=True).returncode, 2)
        self.assertEqual(self.run_check(self.assets, sha="abab").returncode, 2)
        self.assertEqual(self.run_check(self.assets, tag="v0.1.0").returncode, 2)
        self.assertEqual(subprocess.run(["bash", str(SCRIPT), str(self.scratch / "nope"), SYN_TAG, self.sha],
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

    def test_missing_launchers(self):
        for name in (EXE, APPIMAGE):
            d = self.variant()
            (d / name).unlink()
            self.assertRejected(d, f"missing asset: {name}")

    def test_missing_sums(self):
        d = self.variant()
        (d / "SHA256SUMS").unlink()
        self.assertRejected(d, "missing asset: SHA256SUMS")

    def test_subdirectory_and_symlink(self):
        d = self.variant()
        (d / "sub").mkdir()
        self.assertRejected(d, "not a regular file: sub")
        d = self.variant()
        (d / EXE).unlink()
        os.symlink(self.assets / EXE, d / EXE)
        self.assertRejected(d, f"not a regular file: {EXE}")

    def test_flipped_byte(self):
        d = self.variant()
        data = bytearray((d / "ffmpeg-linux-x64-config.txt").read_bytes())
        data[10] ^= 1
        replace(d / "ffmpeg-linux-x64-config.txt", bytes(data))
        self.assertRejected(d, "hash does not match")

    def test_sums_missing_a_line(self):
        d = self.variant()
        lines = (d / "SHA256SUMS").read_text().splitlines()
        replace(d / "SHA256SUMS", ("\n".join(lines[:-1]) + "\n").encode())
        self.assertRejected(d, "does not list exactly")

    def test_sums_with_an_extra_line(self):
        d = self.variant()
        replace(d / "SHA256SUMS", (d / "SHA256SUMS").read_bytes() + f"{'0' * 64}  other.bin\n".encode())
        self.assertRejected(d, "does not list exactly")

    def test_dry_run_manifest(self):
        name = "fo2-kit-linux-x64-manifest.json"
        m = json.loads((self.assets / name).read_bytes())
        m["dry_run"] = True
        self.assertRejected(self.tampered(name, json.dumps(m).encode()), "dry_run")

    def test_manifest_other_commit(self):
        name = "fo2-kit-win-x64-manifest.json"
        m = json.loads((self.assets / name).read_bytes())
        m["git_commit"] = "2" * 40
        self.assertRejected(self.tampered(name, json.dumps(m).encode()), name)

    def test_external_manifest_differs_from_archive(self):
        name = "fo2-kit-linux-x64-manifest.json"
        d = self.tampered(name, (self.assets / name).read_bytes() + b"\n")  # valid JSON, only the bytes differ
        self.assertRejected(d, "manifest.json in the Linux archive differs")

    def test_external_licences_differ_from_archive(self):
        name = "fo2-kit-win-x64-LICENSES.txt"
        d = self.tampered(name, (self.assets / name).read_bytes() + b"x")
        self.assertRejected(d, "LICENSES.txt in the Windows archive differs")

    # the launcher rules, one tampered copy each (SHA256SUMS is refreshed, so only the content rule can fire)
    def test_empty_launchers(self):
        self.assertRejected(self.tampered(EXE, b""), f"{EXE} is empty")
        self.assertRejected(self.tampered(APPIMAGE, b""), f"{APPIMAGE} is empty")

    def test_appimage_without_elf_magic(self):
        self.assertRejected(self.tampered(APPIMAGE, b"#!/bin/sh\n" + fake_appimage()[10:]), "ELF magic")

    def test_appimage_without_type2_magic(self):
        self.assertRejected(self.tampered(APPIMAGE, fake_appimage(b"AI\x01")), "type-2 magic")
        self.assertRejected(self.tampered(APPIMAGE, fake_appimage(b"\x00\x00\x00")), "type-2 magic")

    def test_exe_without_mz(self):
        self.assertRejected(self.tampered(EXE, fake_exe(mz=b"ZM")), "does not start with MZ")

    def test_exe_wrong_machine(self):
        self.assertRejected(self.tampered(EXE, fake_exe(machine=0x014C)), "machine 0x8664")
        self.assertRejected(self.tampered(EXE, fake_exe(machine=0xAA64)), "machine 0x8664")

    def test_exe_without_pe_signature(self):
        self.assertRejected(self.tampered(EXE, fake_exe(pe=b"XX\x00\x00")), "machine 0x8664")

    def test_exe_pe_header_out_of_range(self):
        self.assertRejected(self.tampered(EXE, fake_exe(e_lfanew=0x7FFFFFF0)), "machine 0x8664")
        self.assertRejected(self.tampered(EXE, b"MZ" + b"\x00" * 10), "has no PE header")


class RealNightly(unittest.TestCase):
    """The real nightly from before the launcher files existed: its layout is now a negative case."""

    @classmethod
    def setUpClass(cls):
        if os.environ.get("FO2_PROMOTE_OFFLINE"):
            raise unittest.SkipTest("FO2_PROMOTE_OFFLINE is set")
        need_tools()
        cls.sha = full_sha()
        if cls.sha is None:
            raise unittest.SkipTest(f"commit {SHORT} is not in this checkout")
        scratch_dir(cls)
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

    def test_nightly_without_launchers_is_rejected(self):
        r = subprocess.run(["bash", str(SCRIPT), str(self.assets), TAG, self.sha], capture_output=True, text=True)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn(f"missing asset: {EXE}", r.stderr)
        self.assertIn(f"missing asset: {APPIMAGE}", r.stderr)


if __name__ == "__main__":
    unittest.main()
