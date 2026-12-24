"""tools/release/release_check.sh (two sets: player dir and kit dir) on a synthetic release and on tampered copies.

The synthetic release (SyntheticSet) is built in a temporary directory: small real archives, manifests, licences, a fake
ELF/AppImage and a fake PE launcher, no network. Every tampered copy replaces exactly one file or rule. The signature tests
(Signature) generate a throw-away key with the real `minisign` (`minisign -G -W`) and skip themselves when it is not
installed; the "no verifier installed" paths run with an empty PATH and need nothing."""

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
import zipfile

ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "tools/release/release_check.sh"
KIT_FIXED = ["fo2-kit-linux-x64.tar.zst", "fo2-kit-win-x64.zip", "fo2-kit-linux-x64-manifest.json",
             "fo2-kit-win-x64-manifest.json", "fo2-kit-linux-x64-LICENSES.txt", "fo2-kit-win-x64-LICENSES.txt",
             "ffmpeg-8.1.4.tar.xz", "ffmpeg-linux-x64-config.txt", "ffmpeg-win-x64-config.txt"]
EXE = "FlatOut2Recomp-Launcher-x86_64.exe"
APPIMAGE = "FlatOut2Recomp-Launcher-x86_64.AppImage"
SYN_SHA = "ab" * 20
SYN_TAG = "v0.2.0"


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


def write_sums(kit, player):
    """SHA256SUMS in the kit dir over the nine kit files and the two launchers (eleven lines)."""
    lines = [f"{sha256(kit / n)}  {n}" for n in KIT_FIXED] + [f"{sha256(player / n)}  {n}" for n in (EXE, APPIMAGE)]
    (kit / "SHA256SUMS").write_text("\n".join(sorted(lines, key=lambda l: l.split("  ")[1])) + "\n")


def build_set(root):
    """The two sets for SYN_SHA: root/player (two launchers) and root/kit (nine kit files and SHA256SUMS)."""
    root.mkdir()
    d, player = root / "kit", root / "player"
    d.mkdir()
    player.mkdir()
    for platform in ("linux-x64", "win-x64"):
        manifest = json.dumps({"git_commit": SYN_SHA, "platform": platform, "dry_run": False}).encode()
        licences = f"licences of {platform}\n".encode()
        (d / f"fo2-kit-{platform}-manifest.json").write_bytes(manifest)
        (d / f"fo2-kit-{platform}-LICENSES.txt").write_bytes(licences)
        (d / f"ffmpeg-{platform}-config.txt").write_text(f"configure {platform}\n")
        member = root / ("m-" + platform)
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
    (player / EXE).write_bytes(fake_exe())
    (player / APPIMAGE).write_bytes(fake_appimage())
    write_sums(d, player)


def need_tools():
    for tool in ("jq", "zstd", "unzip", "tar", "sha256sum", "od"):
        if shutil.which(tool) is None:
            raise unittest.SkipTest(f"{tool} is missing")


def scratch_dir(cls):
    base = Path("/tmp/opencode") if Path("/tmp/opencode").is_dir() else Path(tempfile.gettempdir())
    cls.scratch = Path(tempfile.mkdtemp(prefix="release-check.", dir=base))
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
        cls.release = cls.scratch / "release"
        build_set(cls.release)
        cls.player, cls.kit = cls.release / "player", cls.release / "kit"

    def variant(self):
        """A new copy of both sets (player, kit); tamper by replacing files, then refresh SHA256SUMS if only content should differ."""
        root = Path(tempfile.mkdtemp(prefix="v.", dir=self.scratch)) / "set"
        shutil.copytree(self.release, root)
        return root / "player", root / "kit"

    def run_check(self, player, kit, sha=None, tag=SYN_TAG):
        return subprocess.run(["bash", str(SCRIPT), str(player), str(kit), tag, sha or self.sha],
                              capture_output=True, text=True)

    def assertRejected(self, sets, text, **kw):
        r = self.run_check(*sets, **kw)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn(text, r.stderr)

    def tampered_kit(self, name, data):
        player, kit = self.variant()
        replace(kit / name, data)
        write_sums(kit, player)
        return player, kit

    def tampered_launcher(self, name, data):
        player, kit = self.variant()
        replace(player / name, data)
        write_sums(kit, player)
        return player, kit

    def test_set_passes_and_reports_both_sizes(self):
        r = self.run_check(self.player, self.kit)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(r.stdout.strip().splitlines()[-1],
                         f"release_check: ok: {SYN_TAG}, commit {SYN_SHA}, SHA256SUMS digest "
                         f"{sha256(self.kit / 'SHA256SUMS')}, player assets 2, kit assets 10, signature not present")
        self.assertEqual(len(list(self.player.iterdir())), 2)
        self.assertEqual(len(list(self.kit.iterdir())), 10)
        self.assertEqual(len((self.kit / "SHA256SUMS").read_text().splitlines()), 11)

    def test_wrong_commit(self):
        self.assertRejected((self.player, self.kit), "git_commit is not " + "0" * 40, sha="0" * 40)

    def test_usage_errors(self):
        self.assertEqual(subprocess.run(["bash", str(SCRIPT)], capture_output=True).returncode, 2)
        self.assertEqual(subprocess.run(["bash", str(SCRIPT), str(self.kit), SYN_TAG, self.sha],
                                        capture_output=True).returncode, 2)   # the old three-argument form
        self.assertEqual(self.run_check(self.player, self.kit, sha="abab").returncode, 2)
        for tag in ("v0.1", "0.2.0", "nightly-20261223-abababababab", "v0.2.0-rc1", "kit-" + SYN_SHA):
            self.assertEqual(self.run_check(self.player, self.kit, tag=tag).returncode, 2, tag)
        self.assertEqual(self.run_check(self.scratch / "nope", self.kit).returncode, 2)
        self.assertEqual(self.run_check(self.player, self.scratch / "nope").returncode, 2)

    def test_old_single_directory_layout_is_not_supported(self):
        # layout 1: launchers, kit files and SHA256SUMS together in one directory
        player, kit = self.variant()
        one = kit.parent / "one"
        one.mkdir()
        for d in (player, kit):
            for p in d.iterdir():
                shutil.copy(p, one / p.name)
        r = self.run_check(one, one)
        self.assertEqual(r.returncode, 2, r.stdout + r.stderr)
        self.assertIn("layout 1 is not supported", r.stderr)
        # the same set as the player dir with an empty kit dir is no better
        empty = kit.parent / "empty"
        empty.mkdir()
        r = self.run_check(one, empty)
        self.assertEqual(r.returncode, 1)
        self.assertIn("unexpected asset in the player dir", r.stderr)

    # the player dir: exactly the two launchers
    def test_extra_file_in_player_dir(self):
        player, kit = self.variant()
        (player / "notes.txt").write_text("x")
        self.assertRejected((player, kit), "unexpected asset in the player dir: notes.txt")

    def test_sums_in_player_dir(self):
        player, kit = self.variant()
        shutil.copy(kit / "SHA256SUMS", player / "SHA256SUMS")
        self.assertRejected((player, kit), "unexpected asset in the player dir: SHA256SUMS")

    def test_kit_file_in_player_dir(self):
        player, kit = self.variant()
        shutil.copy(kit / "fo2-kit-win-x64.zip", player / "fo2-kit-win-x64.zip")
        self.assertRejected((player, kit), "unexpected asset in the player dir: fo2-kit-win-x64.zip")

    def test_missing_launchers(self):
        for name in (EXE, APPIMAGE):
            player, kit = self.variant()
            (player / name).unlink()
            self.assertRejected((player, kit), f"missing launcher in the player dir: {name}")

    def test_launcher_in_kit_dir(self):
        player, kit = self.variant()
        shutil.copy(player / EXE, kit / EXE)
        self.assertRejected((player, kit), f"unexpected asset in the kit dir: {EXE}")

    # the kit dir: the nine kit files and SHA256SUMS
    def test_extra_file_in_kit_dir(self):
        player, kit = self.variant()
        (kit / "notes.txt").write_text("x")
        self.assertRejected((player, kit), "unexpected asset in the kit dir: notes.txt")

    def test_second_ffmpeg_archive(self):
        player, kit = self.variant()
        (kit / "ffmpeg-9.0.tar.xz").write_text("x")
        self.assertRejected((player, kit), "second FFmpeg")

    def test_missing_kit_file(self):
        player, kit = self.variant()
        (kit / "ffmpeg-win-x64-config.txt").unlink()
        self.assertRejected((player, kit), "missing asset in the kit dir: ffmpeg-win-x64-config.txt")

    def test_missing_sums(self):
        player, kit = self.variant()
        (kit / "SHA256SUMS").unlink()
        self.assertRejected((player, kit), "missing asset in the kit dir: SHA256SUMS")

    def test_subdirectory_and_symlink(self):
        player, kit = self.variant()
        (kit / "sub").mkdir()
        self.assertRejected((player, kit), "not a regular file in the kit dir: sub")
        player, kit = self.variant()
        (player / EXE).unlink()
        os.symlink(self.player / EXE, player / EXE)
        self.assertRejected((player, kit), f"missing launcher in the player dir: {EXE}")   # a link is not a regular file

    # SHA256SUMS
    def test_flipped_byte_in_a_kit_file(self):
        player, kit = self.variant()
        data = bytearray((kit / "ffmpeg-linux-x64-config.txt").read_bytes())
        data[10] ^= 1
        replace(kit / "ffmpeg-linux-x64-config.txt", bytes(data))
        self.assertRejected((player, kit), "hash does not match")

    def test_launcher_hash_wrong_in_sums(self):
        player, kit = self.variant()
        text = (kit / "SHA256SUMS").read_text()
        good = sha256(player / APPIMAGE)
        replace(kit / "SHA256SUMS", text.replace(good, "0" * 64).encode())
        self.assertRejected((player, kit), "a launcher does not match SHA256SUMS")

    def test_launcher_changed_after_sums(self):
        player, kit = self.variant()
        replace(player / EXE, fake_exe() + b"x")
        self.assertRejected((player, kit), "a launcher does not match SHA256SUMS")

    def test_sums_missing_a_line(self):
        for drop in (APPIMAGE, "fo2-kit-win-x64.zip"):
            player, kit = self.variant()
            lines = [l for l in (kit / "SHA256SUMS").read_text().splitlines() if not l.endswith("  " + drop)]
            replace(kit / "SHA256SUMS", ("\n".join(lines) + "\n").encode())
            self.assertRejected((player, kit), "does not list exactly")

    def test_sums_with_a_duplicate_line(self):
        player, kit = self.variant()
        first = (kit / "SHA256SUMS").read_text().splitlines()[0]
        replace(kit / "SHA256SUMS", (kit / "SHA256SUMS").read_bytes() + (first + "\n").encode())
        self.assertRejected((player, kit), "twice")

    def test_sums_with_an_extra_line(self):
        player, kit = self.variant()
        replace(kit / "SHA256SUMS", (kit / "SHA256SUMS").read_bytes() + f"{'0' * 64}  other.bin\n".encode())
        self.assertRejected((player, kit), "does not list exactly")

    def test_sums_name_with_path_separator_or_whitespace(self):
        for odd in ("../evil", "sub/f.txt", "has space", "tab\tname", "-option"):
            player, kit = self.variant()
            lines = (kit / "SHA256SUMS").read_text().splitlines()
            lines[0] = lines[0].split("  ")[0] + "  " + odd
            replace(kit / "SHA256SUMS", ("\n".join(lines) + "\n").encode())
            r = self.run_check(player, kit)
            self.assertEqual(r.returncode, 1, (odd, r.stdout + r.stderr))
            self.assertIn("is not '<sha256>  <plain name>'", r.stderr)

    # manifests and archives
    def test_dry_run_manifest(self):
        name = "fo2-kit-linux-x64-manifest.json"
        m = json.loads((self.kit / name).read_bytes())
        m["dry_run"] = True
        self.assertRejected(self.tampered_kit(name, json.dumps(m).encode()), "dry_run")

    def test_manifest_other_commit(self):
        name = "fo2-kit-win-x64-manifest.json"
        m = json.loads((self.kit / name).read_bytes())
        m["git_commit"] = "2" * 40
        self.assertRejected(self.tampered_kit(name, json.dumps(m).encode()), name)

    def test_external_manifest_differs_from_archive(self):
        name = "fo2-kit-linux-x64-manifest.json"
        sets = self.tampered_kit(name, (self.kit / name).read_bytes() + b"\n")  # valid JSON, only the bytes differ
        self.assertRejected(sets, "manifest.json in the Linux archive differs")

    def test_external_licences_differ_from_archive(self):
        name = "fo2-kit-win-x64-LICENSES.txt"
        sets = self.tampered_kit(name, (self.kit / name).read_bytes() + b"x")
        self.assertRejected(sets, "LICENSES.txt in the Windows archive differs")

    # the launcher rules, one tampered copy each (SHA256SUMS is refreshed, so only the content rule can fire)
    def test_empty_launchers(self):
        self.assertRejected(self.tampered_launcher(EXE, b""), f"{EXE} is empty")
        self.assertRejected(self.tampered_launcher(APPIMAGE, b""), f"{APPIMAGE} is empty")

    def test_appimage_without_elf_magic(self):
        self.assertRejected(self.tampered_launcher(APPIMAGE, b"#!/bin/sh\n" + fake_appimage()[10:]), "ELF magic")

    def test_appimage_without_type2_magic(self):
        self.assertRejected(self.tampered_launcher(APPIMAGE, fake_appimage(b"AI\x01")), "type-2 magic")
        self.assertRejected(self.tampered_launcher(APPIMAGE, fake_appimage(b"\x00\x00\x00")), "type-2 magic")

    def test_exe_without_mz(self):
        self.assertRejected(self.tampered_launcher(EXE, fake_exe(mz=b"ZM")), "does not start with MZ")

    def test_exe_wrong_machine(self):
        self.assertRejected(self.tampered_launcher(EXE, fake_exe(machine=0x014C)), "machine 0x8664")
        self.assertRejected(self.tampered_launcher(EXE, fake_exe(machine=0xAA64)), "machine 0x8664")

    def test_exe_without_pe_signature(self):
        self.assertRejected(self.tampered_launcher(EXE, fake_exe(pe=b"XX\x00\x00")), "machine 0x8664")

    def test_exe_pe_header_out_of_range(self):
        self.assertRejected(self.tampered_launcher(EXE, fake_exe(e_lfanew=0x7FFFFFF0)), "machine 0x8664")
        self.assertRejected(self.tampered_launcher(EXE, b"MZ" + b"\x00" * 10), "has no PE header")


class Signature(unittest.TestCase):
    """--require-signature and a present SHA256SUMS.minisig, with keys generated by the real minisign."""

    @classmethod
    def setUpClass(cls):
        need_tools()
        if shutil.which("minisign") is None:
            raise unittest.SkipTest("minisign is not installed")
        scratch_dir(cls)
        cls.release = cls.scratch / "release"
        build_set(cls.release)
        cls.keys = cls.scratch / "keys"
        cls.keys.mkdir()
        cls.pub, cls.other_pub = cls.make_key("good"), cls.make_key("other")

    @classmethod
    def make_key(cls, name):
        pub, sec = cls.keys / f"{name}.pub", cls.keys / f"{name}.key"
        subprocess.run(["minisign", "-G", "-W", "-f", "-p", str(pub), "-s", str(sec)], check=True, capture_output=True)
        return pub

    def signed(self, key="good", sums=None):
        """A copy of the set whose SHA256SUMS is signed by <key> (over `sums` when given: a signature of other bytes)."""
        root = Path(tempfile.mkdtemp(prefix="s.", dir=self.scratch)) / "set"
        shutil.copytree(self.release, root)
        target = root / "kit" / "SHA256SUMS" if sums is None else sums
        if sums is not None:
            sums.write_bytes((root / "kit" / "SHA256SUMS").read_bytes() + b"")
        subprocess.run(["minisign", "-S", "-s", str(self.keys / f"{key}.key"), "-m", str(target),
                        "-x", str(root / "kit" / "SHA256SUMS.minisig")], check=True, capture_output=True)
        return root / "player", root / "kit"

    def run_check(self, player, kit, *flags, pub=None, env_path=None):
        env = dict(os.environ, FO2_MINISIGN_PUB=str(pub or self.pub))
        if env_path is not None:
            env["PATH"] = env_path
        return subprocess.run(["bash", str(SCRIPT), str(player), str(kit), SYN_TAG, SYN_SHA, *flags],
                              capture_output=True, text=True, env=env)

    def test_good_signature_with_and_without_the_flag(self):
        player, kit = self.signed()
        for flags in ((), ("--require-signature",)):
            r = self.run_check(player, kit, *flags)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertTrue(r.stdout.strip().splitlines()[-1].endswith("kit assets 11, signature verified"), r.stdout)

    def test_missing_signature(self):
        player, kit = self.signed()
        (kit / "SHA256SUMS.minisig").unlink()
        r = self.run_check(player, kit, "--require-signature")
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn("SHA256SUMS.minisig is missing", r.stderr)
        self.assertEqual(self.run_check(player, kit).returncode, 0)   # a draft before signing

    def test_wrong_key(self):
        player, kit = self.signed(key="other")
        for flags in ((), ("--require-signature",)):
            r = self.run_check(player, kit, *flags)
            self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
            self.assertIn("does not verify", r.stderr)

    def test_tampered_sums_after_signing(self):
        player, kit = self.signed()
        # a launcher and its SHA256SUMS line change together: every other rule holds, only the signature breaks
        replace(player / EXE, fake_exe() + b"x")
        write_sums(kit, player)
        r = self.run_check(player, kit, "--require-signature")
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn("does not verify", r.stderr)

    def test_garbled_signature(self):
        player, kit = self.signed()
        (kit / "SHA256SUMS.minisig").write_text("not a signature\n")
        r = self.run_check(player, kit, "--require-signature")
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        r = self.run_check(player, kit)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        (kit / "SHA256SUMS.minisig").write_bytes(b"")
        self.assertEqual(self.run_check(player, kit, "--require-signature").returncode, 1)

    def test_trusted_comment_is_not_trusted(self):
        player, kit = self.signed()
        text = (kit / "SHA256SUMS.minisig").read_text().splitlines()
        text[2] = "trusted comment: something else"   # the global signature covers it: the check must fail
        (kit / "SHA256SUMS.minisig").write_text("\n".join(text) + "\n")
        self.assertEqual(self.run_check(player, kit, "--require-signature").returncode, 1)

    def test_extra_asset_next_to_the_signature_is_still_rejected(self):
        player, kit = self.signed()
        (kit / "SHA256SUMS.minisig.bak").write_text("x")
        r = self.run_check(player, kit, "--require-signature")
        self.assertEqual(r.returncode, 1)
        self.assertIn("unexpected asset in the kit dir: SHA256SUMS.minisig.bak", r.stderr)

    def test_no_verifier_installed(self):
        # an empty PATH holds none of the tools: use a directory with only the symlinks the script needs, but no minisign
        bin_dir = self.scratch / "bin-without-minisign"
        if not bin_dir.exists():
            bin_dir.mkdir()
            for tool in ("jq", "sha256sum", "tar", "zstd", "unzip", "cmp", "od", "tr", "cut", "sort", "find", "mapfile",
                         "cat", "rm", "grep", "sed", "mktemp", "dirname", "head", "tail", "awk", "env", "basename"):
                found = shutil.which(tool)
                if found:
                    os.symlink(found, bin_dir / tool)
            os.symlink(shutil.which("bash"), bin_dir / "bash")
        player, kit = self.signed()
        r = self.run_check(player, kit, "--require-signature", env_path=str(bin_dir))
        self.assertEqual(r.returncode, 2, r.stdout + r.stderr)
        self.assertIn("needs minisign", r.stderr)
        r = self.run_check(player, kit, env_path=str(bin_dir))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("NOT checked", r.stderr)
        self.assertTrue(r.stdout.strip().splitlines()[-1].endswith("kit assets 11, signature not checked"))
        # no signature and no verifier, without the flag: nothing to say
        plain = (self.release / "player", self.release / "kit")
        r = self.run_check(*plain, env_path=str(bin_dir))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_the_real_public_key_is_a_valid_key_file(self):
        # the committed key must at least parse: a signature by another key is rejected cleanly (exit 1, not a crash)
        player, kit = self.signed()
        r = subprocess.run(["bash", str(SCRIPT), str(player), str(kit), SYN_TAG, SYN_SHA, "--require-signature"],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn("does not verify against minisign.pub", r.stderr)

if __name__ == "__main__":
    unittest.main()
