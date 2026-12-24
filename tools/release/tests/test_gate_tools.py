"""gate_compare.py and gate_run.py (dev tools of the stable gate), on small synthetic trees."""

import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

RELEASE = Path(__file__).resolve().parents[1]


def compare(a, b, names, crlf=None):
    cmd = [sys.executable, "-I", str(RELEASE / "gate_compare.py"), str(a), str(b), "--names", str(names)]
    if crlf:
        cmd += ["--crlf-list", str(crlf)]
    return subprocess.run(cmd, capture_output=True, text=True)


class Compare(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        for w in "ab":
            for sub, name, data in (("gen", "f.c", b"x\n"), ("include", "h.h", b"h\n"),
                                    ("gen", "lift_stats.json", b'{"seconds": 1, "n": 2}')):
                p = self.root / w / "build" / sub / name
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(data)

    def test_identical_and_seconds(self):
        (self.root / "b/build/gen/lift_stats.json").write_bytes(b'{"seconds": 9, "n": 2}')
        r = compare(self.root / "a", self.root / "b", self.root / "n")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("identical 2, crlf 0, stats 1, unexplained 0", r.stdout)

    def test_other_json_field_differs(self):
        (self.root / "b/build/gen/lift_stats.json").write_bytes(b'{"seconds": 9, "n": 3}')
        self.assertEqual(compare(self.root / "a", self.root / "b", self.root / "n").returncode, 1)

    def test_crlf_only_when_listed(self):
        (self.root / "b/build/include/h.h").write_bytes(b"h\r\n")
        r = compare(self.root / "a", self.root / "b", self.root / "n")
        self.assertEqual(r.returncode, 1)
        listed = self.root / "crlf.txt"
        listed.write_text("# comment\ninclude/*.h\n")
        r = compare(self.root / "a", self.root / "b", self.root / "n", listed)
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("crlf 1", r.stdout)

    def test_missing_file_and_content_difference(self):
        (self.root / "b/build/gen/f.c").write_bytes(b"y\n")
        (self.root / "b/build/gen/extra.c").write_bytes(b"")
        r = compare(self.root / "a", self.root / "b", self.root / "n")
        self.assertEqual(r.returncode, 1)
        self.assertIn("unexplained 1", r.stdout)
        self.assertIn("only_in_b 1", r.stdout)
        # names go to the file, not to stdout
        self.assertNotIn("f.c", r.stdout)
        self.assertIn("gen/f.c", (self.root / "n").read_text())


LIB = RELEASE / "gate_lib.sh"


def lib(script, *args, env=None):
    return subprocess.run([shutil.which("bash"), "-c", f'source "{LIB}"; {script}', "_", *args], capture_output=True, text=True, env=env)


class GateLib(unittest.TestCase):
    """The offline-testable parts of the launcher steps in gate.sh (gate.sh itself is a heavy job and is not run)."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.kit = b"kit archive bytes"
        self.digest = hashlib.sha256(self.kit).hexdigest()
        (self.root / "SHA256SUMS").write_text(f"{self.digest}  fo2-kit-linux-x64.tar.zst\n{'1' * 64}  other.txt\n")
        d = self.root / "downloads" / "nightly-20261223-abababababab" / "dda8c0e5identity"
        d.mkdir(parents=True)
        (d / "fo2-kit-linux-x64.tar.zst").write_bytes(self.kit)

    def check(self, tag="nightly-20261223-abababababab"):
        return lib('gate_check_kit_download "$@"', str(self.root / "SHA256SUMS"), str(self.root / "downloads"), tag,
                   "fo2-kit-linux-x64.tar.zst")

    def test_downloaded_kit_matches(self):
        r = self.check()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn(self.digest, r.stdout)

    def test_downloaded_kit_differs(self):
        (self.root / "downloads/nightly-20261223-abababababab/dda8c0e5identity/fo2-kit-linux-x64.tar.zst").write_bytes(b"other")
        r = self.check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("SHA256SUMS says", r.stderr)

    def test_downloaded_kit_missing_or_wrong_release_or_symlink(self):
        self.assertEqual(self.check("nightly-20261223-cdcdcdcdcdcd").returncode, 1)
        f = self.root / "downloads/nightly-20261223-abababababab/dda8c0e5identity/fo2-kit-linux-x64.tar.zst"
        real = self.root / "real"
        f.rename(real)
        f.symlink_to(real)
        self.assertEqual(self.check().returncode, 1)

    def test_sums_line_must_be_unique(self):
        sums = self.root / "SHA256SUMS"
        sums.write_text(sums.read_text() + f"{'2' * 64}  fo2-kit-linux-x64.tar.zst\n")
        self.assertEqual(self.check().returncode, 1)
        sums.write_text("")
        self.assertEqual(self.check().returncode, 1)

    def test_copy_verified(self):
        src = self.root / "src"
        src.write_bytes(b"abc")
        good = hashlib.sha256(b"abc").hexdigest()
        self.assertEqual(lib('gate_copy_verified "$@"', str(src), str(self.root / "dst"), good).returncode, 0)
        self.assertEqual((self.root / "dst").read_bytes(), b"abc")
        self.assertEqual(lib('gate_copy_verified "$@"', str(src), str(self.root / "dst2"), "0" * 64).returncode, 1)

    def test_fuse_check_needs_the_device_and_a_fusermount(self):
        r = lib("gate_fuse_usable; echo $?", env={"PATH": "/nonexistent"})
        self.assertEqual(r.stdout.strip(), "1")


class GateLayout2(unittest.TestCase):
    """gate_python_identity and gate_update_check (gate_lib.sh), on stubs."""

    def test_update_check_passes_only_on_exact_output_and_exit_0(self):
        good = "update: none (same commit)"
        self.assertEqual(lib('gate_update_check printf "%s\\n" "$1"', good).returncode, 0)
        self.assertEqual(lib('gate_update_check printf "%s\\r\\n" "$1"', good).returncode, 0)   # Wine's line ends
        for bad in ("update: unavailable (rate limit)", "update: available nightly-20261224-abababababab " + "ab" * 20,
                    "update: none (behind)", "", good + " ", "x " + good):
            r = lib('gate_update_check printf "%s\\n" "$1"', bad)
            self.assertEqual(r.returncode, 1, bad)
        r = lib('gate_update_check printf "%s\\n%s\\n" "$1" "$2"', good, "extra")
        self.assertEqual(r.returncode, 1)
        r = lib('gate_update_check sh -c \'echo "$1"; exit 1\' _ "$1"', good)   # the right text but a failed run
        self.assertEqual(r.returncode, 1)
        self.assertIn("exited 1", r.stderr)

    def identity(self, path):
        home = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, home, ignore_errors=True)
        return lib('gate_python_identity "$@"', path, home)

    def test_identity_names_the_interpreter_and_its_modules(self):
        r = self.identity(str(Path(sys.executable).parent))
        lines = {l.split(" ", 1)[0]: l for l in r.stdout.splitlines()}
        for key in ("interpreter", "version", "venv", "capstone", "pefile"):
            self.assertIn(key, lines, r.stdout)
        self.assertRegex(lines["version"], r"^version \d+\.\d+\.\d+")
        self.assertEqual(r.returncode, 0 if "missing" not in r.stdout else 1)

    def test_identity_of_a_venv_says_it_is_emulated(self):
        with tempfile.TemporaryDirectory() as tmp:
            venv = Path(tmp) / "v"
            subprocess.run([sys.executable, "-m", "venv", "--without-pip", "--system-site-packages", str(venv)], check=True)
            r = self.identity(f"{venv}/bin:/usr/bin:/bin")
            self.assertIn("venv yes", r.stdout)
            self.assertIn("player prerequisite emulated by a venv", r.stdout)
            self.assertIn(str(venv), r.stdout.splitlines()[0])   # found as <venv>/bin/python3, resolved to the base

    def test_identity_without_a_venv_has_no_emulation_line(self):
        base = subprocess.run([sys.executable, "-c", "import sys;print(sys.base_prefix)"], capture_output=True, text=True).stdout.strip()
        if sys.prefix != sys.base_prefix:
            self.skipTest("the tests themselves run in a venv")
        r = self.identity("/usr/bin:/bin")
        self.assertIn("venv no", r.stdout)
        self.assertNotIn("emulated", r.stdout)

    def test_identity_without_capstone_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            venv = Path(tmp) / "v"
            subprocess.run([sys.executable, "-m", "venv", "--without-pip", str(venv)], check=True)   # no system site packages
            r = self.identity(f"{venv}/bin:/nonexistent")
            self.assertEqual(r.returncode, 1)
            self.assertIn("capstone missing", r.stdout)


class GateScript(unittest.TestCase):
    """What gate.sh must do for the player's path, checked on its text (the run itself is a heavy job)."""

    text = (RELEASE / "gate.sh").read_text()

    def test_syntax(self):
        for name in ("gate.sh", "gate_lib.sh"):
            self.assertEqual(subprocess.run(["bash", "-n", str(RELEASE / name)]).returncode, 0, name)

    def test_headless_install_arguments_and_clean_environment(self):
        t = self.text
        self.assertIn("--headless-install --channel nightly --release \"$tag\" --game \"$game\" --data-dir \"$ld\"", t)
        self.assertIn('lenv=(env -i "PATH=$lpath" "HOME=$G/linux/home"', t)
        self.assertIn("GATE_LAUNCHER_PATH:-/usr/bin:/bin", t)
        self.assertNotIn(".venv", t.split("# ---- Linux", 1)[1].split("# ---- Wine", 1)[0].replace("no .venv", ""))
        self.assertIn("chmod +x", t)

    def test_launcher_install_replaces_the_separate_linux_build(self):
        t = self.text
        self.assertNotIn("extract_linux", t)
        self.assertNotIn("fo2build.py\" --game \"$game\" --work \"$G/linux", t)
        for needle in ('FO2_EXE=$linst/fo2.x86_64 step linux_smoke', 'FO2_EXE=$linst/fo2.x86_64 step linux_race',
                       'smoke.sh" installed "$linst"', 'gate_compare.py" "$lwork"', 'gate_check_kit_download',
                       '"$ld/data/work:$ld/data/install"'):
            self.assertIn(needle, t)

    def test_the_two_sets_download_verify_and_update_check(self):
        t = self.text
        order = [t.index(x) for x in ('fetch_release "$tag" assets 2', 'sha=$(deref_tag "$tag")', 'kit_tag=kit-$sha',
                                       'fetch_release "$kit_tag" kit 10', 'check sums_names sums_validate',
                                       'check sha256sum_c', 'check promote_check', 'check check_kit_linux')]
        self.assertEqual(order, sorted(order))
        self.assertIn('[[ $(deref_tag "$kit_tag") == "$sha" ]]', t)
        self.assertIn("sha256sum --strict -c SHA256SUMS", t)
        self.assertIn('promote_check.sh" "$G/assets" "$G/kit" "$tag" "$sha"', t)
        self.assertIn('ln "$f" "$G/union/${f##*/}"', t)
        self.assertIn('check_kit.py" "$G/kit/fo2-kit-linux-x64.tar.zst"', t)
        self.assertIn('gate_check_kit_download "$G/kit/SHA256SUMS"', t)
        self.assertNotIn('"$G/assets/SHA256SUMS"', t)
        # every asset in its own new, empty directory first
        self.assertIn('mkdir "$G/dl/$set/$name.d"', t)
        # the update check is blocking on Linux, a gap under Wine, and uses the release's tag
        self.assertIn('check launcher_update_check gate_update_check', t)
        self.assertIn('--check-update --channel nightly --release "$tag"', t)
        self.assertIn("GAP   wine_launcher_update_check", t)
        # the interpreter is recorded the launcher's way
        self.assertIn('check linux_python gate_python_identity "$lpath" "$G/linux/home"', t)

    def test_wine_launcher_and_skip_wine(self):
        t = self.text
        wine = t.split("# ---- Wine", 1)[1]
        self.assertIn("--version", wine.split("wpy=", 1)[0])
        self.assertIn("--self-check", wine.split("wpy=", 1)[0])
        self.assertIn("GATE_SKIP_WINE", t)
        self.assertIn("((partial)) && finish 3", t)


class Run(unittest.TestCase):
    def run_it(self, limit, *command):
        with tempfile.TemporaryDirectory() as tmp:
            result = Path(tmp) / "r.json"
            (Path(tmp) / "d").mkdir()
            (Path(tmp) / "d" / "f").write_bytes(b"x" * 100000)
            p = subprocess.run([sys.executable, "-I", str(RELEASE / "gate_run.py"), "--limit", str(limit),
                                "--result", str(result), "--disk", str(Path(tmp) / "d"), "--", *command])
            return p.returncode, json.loads(result.read_text())

    def test_exit_code_and_measures(self):
        code, r = self.run_it(30, sys.executable, "-c", "import sys; sys.exit(7)")
        self.assertEqual(code, 7)
        self.assertEqual(r["exit"], 7)
        self.assertGreaterEqual(r["peak_disk_bytes"], 100000)
        self.assertFalse(r["timed_out"])

    def test_peak_disk_by_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            a, b = Path(tmp) / "work", Path(tmp) / "install"
            a.mkdir()
            b.mkdir()
            (a / "f").write_bytes(b"x" * 300000)
            (b / "g").write_bytes(b"y" * 100000)
            result = Path(tmp) / "r.json"
            subprocess.run([sys.executable, "-I", str(RELEASE / "gate_run.py"), "--limit", "30", "--result", str(result),
                            "--disk", str(a), "--disk", str(b), "--", sys.executable, "-c", "pass"], check=True)
            r = json.loads(result.read_text())
        by = r["peak_disk_by_dir"]
        self.assertEqual([e["dir"] for e in by], [str(a), str(b)])
        self.assertGreaterEqual(by[0]["bytes"], 300000)
        self.assertGreaterEqual(by[1]["bytes"], 100000)
        self.assertLess(by[1]["bytes"], by[0]["bytes"])
        self.assertGreaterEqual(r["peak_disk_bytes"], by[0]["bytes"] + by[1]["bytes"])

    def test_time_limit_kills_the_group(self):
        code, r = self.run_it(2, "bash", "-c", "sleep 60 & sleep 60")
        self.assertEqual(code, 124)
        self.assertTrue(r["timed_out"])
        self.assertLess(r["seconds"], 20)


if __name__ == "__main__":
    unittest.main()
