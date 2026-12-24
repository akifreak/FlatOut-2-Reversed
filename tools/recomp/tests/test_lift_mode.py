#!/usr/bin/env python3
"""Game-free checks for the developer lift route and its completion stamps."""

import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


RECOMP = Path(__file__).resolve().parents[1]


class LiftModeTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="fo2-lift-mode-")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.exe = self.root / "exe work"
        self.dll = self.root / "dll work"
        self.gen = self.root / "gen"
        for path in (self.exe, self.dll, self.gen):
            path.mkdir()
        self.env = os.environ.copy()
        for name in ("FO2_LIFTER", "FO2LIFT", "FO2_DLL_CATALOG"):
            self.env.pop(name, None)

    def bash(self, script, *args, check=True, **env):
        return subprocess.run(
            ["bash", "-eu", "-c", script, "lift-mode-test", RECOMP, *args],
            cwd=self.root, env={**self.env, **env}, check=check,
            capture_output=True, text=True, timeout=10,
        )

    def stamp(self, **env):
        return self.bash(
            'source "$1/lift_mode.sh"; configure_lift_route "$PWD"; printf "%s" "$route_stamp"',
            **env,
        ).stdout

    def test_default_and_binary_fingerprint(self):
        self.assertEqual(self.stamp(FO2_LIFTER="python"), "python")
        self.assertIn("requires an executable fo2lift", self.bash(
            'source "$1/lift_mode.sh"; configure_lift_route "$PWD"', check=False).stderr)  # rust is the default
        binary = self.root / "bin dir" / "fo2lift"
        binary.parent.mkdir()
        binary.write_text('#!/bin/sh\nprintf "%s\\n" "$LIFT_TEST_VERSION"\n')
        binary.chmod(0o755)
        flags = {"FO2_LIFTER": "rust", "FO2LIFT": str(binary.relative_to(self.root)),
                 "LIFT_TEST_VERSION": "fo2lift v1"}
        digest = hashlib.sha256(binary.read_bytes()).hexdigest()
        earlier = self.stamp(**flags)
        self.assertEqual(earlier, f"rust\nsha256={digest}\nversion=fo2lift v1")
        self.assertNotEqual(earlier, self.stamp(**{**flags, "LIFT_TEST_VERSION": "fo2lift v2"}))
        with binary.open("a") as stream:
            stream.write("# changed bytes\n")
        self.assertNotEqual(earlier, self.stamp(**flags))
        default = self.root / "tools/fo2lift/target/release/fo2lift"
        default.parent.mkdir(parents=True)
        shutil.copy2(binary, default)
        self.assertEqual(self.stamp(**flags), self.stamp(FO2_LIFTER="rust", LIFT_TEST_VERSION="fo2lift v1"))

    def test_missing_binary_and_invalid_route_fail_before_lift_setup(self):
        recomp = self.root / "tools/recomp"
        recomp.mkdir(parents=True)
        for name in ("lift.sh", "lift_mode.sh", "dll_catalog_mode.sh"):
            shutil.copyfile(RECOMP / name, recomp / name)
        for flags, message in (
            ({"FO2_LIFTER": "rust", "FO2LIFT": str(self.root / "missing")}, "requires an executable fo2lift"),
            ({"FO2_LIFTER": "invalid"}, "must be python or rust"),
        ):
            result = subprocess.run(
                ["bash", recomp / "lift.sh"], env={**self.env, **flags},
                capture_output=True, text=True, timeout=10,
            )
            self.assertEqual(result.returncode, 1)
            self.assertIn(message, result.stderr)
            self.assertFalse((self.root / "build").exists())

    def test_exe_route_changes_clear_dependent_state_and_keep_inputs(self):
        rust = "rust\nsha256=one\nversion=test"
        for previous, mode, completed, keep in (
            (None, "python", True, True),
            ("python", "python", True, True),
            ("python", rust, True, False),
            (rust, rust, True, True),
            (rust, rust.replace("one", "two"), True, False),
            (rust, "python", True, False),
            (None, "python", False, False),
        ):
            with self.subTest(previous=previous, mode=mode, completed=completed):
                stamp = self.exe / "catalog.mode"
                stamp.unlink(missing_ok=True)
                if previous is not None:
                    stamp.write_text(previous + "\n")
                stale = [self.exe / n for n in ("catalog.done", "lift.done", "catalog.json",
                                                "seeds_all.json", "jumptable_seeds.json")]
                stale.append(self.gen / "lw.done")
                kept = [self.exe / n for n in ("FlatOut2.exe", "rtti_seeds.json",
                                               "vtable_seeds.json", "reloc_seeds.json")]
                for path in stale + kept:
                    path.touch()
                if not completed:
                    (self.exe / "catalog.done").unlink()
                self.bash(
                    'source "$1/lift_mode.sh"; invalidate_exe_catalog_on_mode_change "$2" "$3" "$4"',
                    self.exe, self.gen, mode,
                )
                self.assertTrue(all(path.exists() == keep for path in stale))
                self.assertTrue(all(path.exists() for path in kept))
                self.assertEqual(stamp.exists(), keep and previous is not None)

    def test_dll_catalog_and_preparation_keys_are_separate(self):
        prep = self.dll / "prepare.mode"
        catalog = self.dll / "catalog.mode"
        image = self.dll / "d3dx9_30.dll"
        seed = self.dll / "reloc_seeds.json"
        for path in (image, seed):
            path.touch()
        catalog.write_text("cached\n")
        rust = "rust\nsha256=one\nversion=test"

        def needs_prepare(mode):
            result = self.bash(
                'source "$1/lift_mode.sh"; if dll_needs_prepare "$2" "$3"; then echo yes; fi',
                self.dll, mode,
            )
            return bool(result.stdout)

        self.assertFalse(needs_prepare("python"))  # legacy cached/full stamp
        self.assertTrue(needs_prepare(rust))
        prep.write_text(rust + "\n")
        catalog.write_text("cached\n" + rust + "\n")
        for path in (self.dll / "catalog.json", self.dll / "lift.done", self.gen / "lw.done"):
            path.touch()
        self.bash(
            'source "$1/dll_catalog_mode.sh"; invalidate_dll_catalog_on_mode_change "$2" "$3" "$4"',
            self.dll, self.gen, "full\n" + rust,
        )
        self.assertFalse((self.dll / "lift.done").exists())
        self.assertFalse((self.gen / "lw.done").exists())
        self.assertFalse(needs_prepare(rust))  # DLL mode alone leaves preparation valid
        self.assertTrue(needs_prepare("python"))
        self.assertTrue(needs_prepare(rust.replace("one", "two")))
        image.unlink()
        self.assertTrue(needs_prepare(rust))


if __name__ == "__main__":
    unittest.main()
