import hashlib
import json
from pathlib import Path
import shutil
import stat
import subprocess
import tarfile
import tempfile
import unittest
import warnings
import zipfile

from tools.release.check_kit import PAD_ICONS, check_archive


class CheckKitTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def manifest(self, members):
        return json.dumps({
            "kit_version": 1, "git_commit": "0" * 40, "platform": "linux-x64",
            "dry_run": True,
            "files": {name: hashlib.sha256(data).hexdigest() for name, data in members},
        }).encode()

    def zip(self, *members):
        path = self.root / "kit.zip"
        with zipfile.ZipFile(path, "w") as archive:
            for name, data in members:
                archive.writestr(name, data)
            archive.writestr("manifest.json", self.manifest(members))
        return path

    def test_allowed_members(self):
        icons = Path(__file__).resolve().parents[3] / PAD_ICONS
        path = self.zip(("CMakeLists.txt", b"source"), (PAD_ICONS, icons.read_bytes()))
        self.assertEqual(check_archive(path), ["CMakeLists.txt", "manifest.json", PAD_ICONS])

    def test_pefile_ordinal_tables(self):
        names = [f"tools/python/ordlookup/{name}.py"
                 for name in ("__init__", "oleaut32", "ws2_32", "wsock32")]
        self.assertEqual(check_archive(self.zip(*((name, b"source") for name in names))),
                         ["manifest.json", *names])

    def test_off_allowlist(self):
        for name in ("extra.txt", "build/gen/recomp_0000.c", "build/lift/FlatOut2.exe",
                     "assets/data.bfs", "src/physics/recomp_dispatch.c",
                     "src/physics/d3dx_recomp_0000.c", "src/physics/nfs_lw.h",
                     "src/physics/fo2_lift_patches.h", "src/physics/fo2_exe_profile.h",
                     "src/physics/fo2_text_tables.h", "external/FlatOut-2-decomp/thing",
                     "tools/cmake/share/cmake-4/foo/game.bfs", "src/physics/hidden/deep.c"):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "off-allowlist"):
                check_archive(self.zip((name, b"data")))

    def test_disguised_generated_code(self):
        with self.assertRaisesRegex(ValueError, "generated lift source"):
            check_archive(self.zip(("src/physics/innocent.c",
                                    b"/* AUTO-GENERATED from input by run_lift.py */")))

    def test_rebuilt_bfs_under_pad_icons_path(self):
        with self.assertRaisesRegex(ValueError, "does not match"):
            check_archive(self.zip((PAD_ICONS, b"wrong bytes")))

    def test_unsafe_paths(self):
        for name in ("../CMakeLists.txt", "/CMakeLists.txt", "src/physics\\foo.c",
                     "src/physics/foo.c:bad", "src//foo.c", "src/physics/CON.c"):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "unsafe"):
                check_archive(self.zip((name, b"data")))

    def test_symlink(self):
        target = zipfile.ZipInfo("src/physics/chassis.c")
        target.create_system = 3
        target.external_attr = (stat.S_IFLNK | 0o777) << 16
        path = self.root / "kit.zip"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr(target, "../target")
        with self.assertRaisesRegex(ValueError, "non-regular"):
            check_archive(path)

    def test_duplicate(self):
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            path = self.zip(("CMakeLists.txt", b"first"), ("CMakeLists.txt", b"second"))
        with self.assertRaisesRegex(ValueError, "duplicate"):
            check_archive(path)

    def test_mismatched_manifest(self):
        path = self.root / "kit.zip"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("CMakeLists.txt", "actual")
            archive.writestr("manifest.json", self.manifest([("CMakeLists.txt", b"expected")]))
        with self.assertRaisesRegex(ValueError, "manifest"):
            check_archive(path)

    @unittest.skipUnless(shutil.which("zstd"), "requires zstd")
    def test_tar_archive(self):
        payload = self.root / "CMakeLists.txt"
        payload.write_bytes(b"source")
        manifest = self.root / "manifest.json"
        manifest.write_bytes(self.manifest([(payload.name, b"source")]))
        tar = self.root / "kit.tar"
        with tarfile.open(tar, "w") as archive:
            for path in (payload, manifest):
                archive.add(path, arcname=path.name)
        output = self.root / "kit.tar.zst"
        subprocess.run(["zstd", "-q", str(tar), "-o", str(output)], check=True)
        self.assertEqual(check_archive(output), ["CMakeLists.txt", "manifest.json"])
