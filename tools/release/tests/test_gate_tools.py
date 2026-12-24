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

    def test_the_builder_runs_under_a_clean_environment(self):
        t = self.text
        self.assertIn('lenv=(env -i "PATH=$lpath" "HOME=$G/linux/home"', t)
        self.assertIn("GATE_LAUNCHER_PATH:-/usr/bin:/bin", t)
        self.assertNotIn(".venv", t.split("# ---- Linux", 1)[1].split("# ---- Wine", 1)[0].replace("no .venv", ""))
        self.assertIn("chmod +x", t)
        self.assertIn('python3 -I "$G/linux/kit/tools/release/fo2build.py" --game "$game" --work "$ld/data/work" --out "$ld/data/install"', t)
        # the launcher cannot see drafts: no install through it, no channel, no update check against a draft
        for gone in ("--headless-install", "--channel", "--check-update", "launcher_update_check", "launcher_kit_hash", "nightly"):
            self.assertNotIn(gone, "\n".join(l for l in t.splitlines() if not l.lstrip().startswith("#")), gone)

    def test_the_linux_build_replaces_nothing_else_and_feeds_the_smoke_tests(self):
        t = self.text
        for needle in ('FO2_EXE=$linst/fo2.x86_64 step linux_smoke', 'FO2_EXE=$linst/fo2.x86_64 step linux_race',
                       'smoke.sh" installed "$linst"', 'gate_compare.py" "$lwork"', '"$ld/data/work:$ld/data/install"'):
            self.assertIn(needle, t)

    def test_the_two_drafts_download_verify(self):
        t = self.text
        order = [t.index(x) for x in ('if [[ $use_gh == 1 ]]; then fetch_set_gh; else fetch_set_artifacts; fi',
                                       'line "PASS  download of the player draft', 'line "PASS  download of the kit draft',
                                       'check sums_names sums_validate', 'check sha256sum_c', 'check release_check',
                                       'check check_kit_linux', 'check extract_linux')]
        self.assertEqual(order, sorted(order))
        self.assertIn("sha256sum --strict -c SHA256SUMS", t)
        self.assertIn('release_check.sh" "$G/assets" "$G/kit" "$tag" "$sha"', t)
        self.assertNotIn("--require-signature", t)   # the signature does not exist yet: publish.sh checks it
        self.assertIn('ln "$G/dl/$set/$name.d/$name" "$G/$set/$name"', t)
        self.assertIn('mkdir "$G/dl/$set/$name.d"', t)
        self.assertIn('check_kit.py" "$G/kit/fo2-kit-linux-x64.tar.zst"', t)
        self.assertIn('check linux_python gate_python_identity "$lpath" "$G/linux/home"', t)

    def test_drafts_are_read_from_artifacts_unless_gh_is_asked_for(self):
        t = self.text
        self.assertIn("use_gh=${GATE_GH_AUTH:-0}", t)
        self.assertIn('event=workflow_dispatch&status=success', t)
        self.assertIn('display_title == $t', t)
        self.assertIn('"draft v$version"', t)
        self.assertIn("draft-player", t)
        self.assertIn("draft-kit", t)
        # the token travels on curl's stdin to api.github.com only, the artifact's redirect target gets none
        self.assertIn("-K - ", t)
        self.assertNotRegex(t, r"-H ['\"]Authorization")
        self.assertIn("api_url=https://api.github.com/repos/$slug", t)
        redirect = t.split('loc=$(', 1)[1].split("unzip -q", 1)[0]
        self.assertIn("curl -fsSL --proto '=https' --proto-redir '=https' -A \"$UA\" -o \"$zip\" \"$loc\"", redirect)
        self.assertNotIn("Authorization", redirect)
        self.assertIn('[[ $url =~ ^https://api\\.github\\.com/repos/', t)

    def test_wine_launcher_and_skip_wine(self):
        t = self.text
        wine = t.split("# ---- Wine", 1)[1]
        self.assertIn("--version", wine.split("wpy=", 1)[0])
        self.assertIn("--self-check", wine.split("wpy=", 1)[0])
        self.assertIn("GATE_SKIP_WINE", t)
        self.assertIn("((partial)) && finish 3", t)


class GateArtifacts(unittest.TestCase):
    """The artifact download of gate.sh (api_get ... fetch_set_artifacts, cut out of the script) against a stub `curl`
    that serves a small fake of the GitHub API, the artifact redirect and the blob. No network."""

    CURL = r"""#!/usr/bin/env python3
import json, os, sys, zipfile, io
args = sys.argv[1:]
url = args[-1]
cfg = sys.stdin.read() if "-K" in args else ""
open(os.environ["STUB_LOG"], "a").write(json.dumps({"url": url, "config": cfg, "args": args}) + "\n")
state = json.load(open(os.environ["STUB_STATE"]))
def out(data):
    if "-o" in args and args[args.index("-o") + 1] != "/dev/null":
        open(args[args.index("-o") + 1], "wb").write(data)
    elif "-D" not in args:
        sys.stdout.buffer.write(data)
base = "https://api.github.com/repos/owner/repo/"
if url.startswith(base + "actions/workflows/release.yml/runs"):
    assert "Bearer" in cfg
    out(json.dumps({"workflow_runs": state["runs"]}).encode())
elif url.startswith(base + "actions/runs/") and "/artifacts" in url:
    assert "Bearer" in cfg
    out(json.dumps({"artifacts": state["artifacts"]}).encode())
elif url.startswith(base + "actions/artifacts/"):
    assert "Bearer" in cfg
    if "-D" in args:
        sys.stdout.write("HTTP/2 302\r\nlocation: https://blob.example/" + url.split("/")[-2] + "\r\n\r\n")
    else:
        sys.exit(22)
elif url.startswith("https://blob.example/"):
    assert "Bearer" not in cfg and "Authorization" not in " ".join(args)
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        for name, text in state["blobs"][url.rsplit("/", 1)[1]].items():
            z.writestr(name, text)
    out(buf.getvalue())
else:
    sys.stderr.write("unexpected url " + url + "\n")
    sys.exit(22)
"""

    @classmethod
    def functions(cls):
        text = (RELEASE / "gate.sh").read_text()
        return text[text.index("api_url=https://api.github.com"):text.index('mkdir "$G/dl"\nsha= run_id=')]

    def run_fetch(self, runs, artifacts=None, blobs=None, token="secret-token-value"):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "bin").mkdir()
            curl = tmp / "bin" / "curl"
            curl.write_text(self.CURL)
            curl.chmod(0o755)
            (tmp / "token").write_text(token + "\n")
            (tmp / "state.json").write_text(json.dumps({"runs": runs, "artifacts": artifacts or [], "blobs": blobs or {}}))
            (tmp / "G").mkdir()
            for d in ("dl", "assets", "kit"):
                (tmp / "G" / d).mkdir()
            script = f"""set -uo pipefail
G={tmp / 'G'}; report={tmp / 'report'}; slug=owner/repo; UA=release-check; version=0.2.0
FO2_GITHUB_TOKEN_FILE={tmp / 'token'}
line() {{ echo "$*"; }}
finish() {{ echo "finish $1"; exit "$1"; }}
{self.functions()}
fetch_set_artifacts
echo "sha=$sha run=$run_id"
"""
            r = subprocess.run(["bash", "-c", script], capture_output=True, text=True,
                               env={"PATH": f"{tmp / 'bin'}:/usr/bin:/bin", "STUB_LOG": str(tmp / "log"),
                                    "STUB_STATE": str(tmp / "state.json")})
            names = {d: sorted(p.name for p in (tmp / "G" / d).iterdir()) for d in ("assets", "kit")}
            log = (tmp / "log").read_text() if (tmp / "log").exists() else ""
            return r, names, log

    SHA = "ab" * 20
    RUN = {"id": 77, "display_title": "draft v0.2.0", "head_branch": "main", "head_sha": SHA, "conclusion": "success",
           "created_at": "2026-12-24T10:00:00Z"}
    ARTS = [{"name": "draft-kit", "expired": False, "archive_download_url": "https://api.github.com/repos/owner/repo/actions/artifacts/11/zip"},
            {"name": "draft-player", "expired": False, "archive_download_url": "https://api.github.com/repos/owner/repo/actions/artifacts/12/zip"},
            {"name": "kit-linux-x64", "expired": False, "archive_download_url": "https://api.github.com/repos/owner/repo/actions/artifacts/13/zip"}]
    BLOBS = {"11": {"SHA256SUMS": "x\n", "fo2-kit-win-x64.zip": "z"}, "12": {"FlatOut2Recomp-Launcher-x86_64.exe": "e"}}

    def test_the_newest_matching_run_is_used_and_both_sets_land_in_their_directories(self):
        older = dict(self.RUN, id=70, head_sha="cd" * 20, created_at="2026-12-23T10:00:00Z")
        other = dict(self.RUN, id=71, display_title="draft v0.1.9")
        failed = dict(self.RUN, id=72, conclusion="failure")
        elsewhere = dict(self.RUN, id=73, head_branch="topic")
        r, names, log = self.run_fetch([older, self.RUN, other, failed, elsewhere], self.ARTS, self.BLOBS)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn(f"sha={self.SHA} run=77", r.stdout)
        self.assertEqual(names["kit"], ["SHA256SUMS", "fo2-kit-win-x64.zip"])
        self.assertEqual(names["assets"], ["FlatOut2Recomp-Launcher-x86_64.exe"])
        # the token reached api.github.com only (on stdin, not in an argument) and never the blob host or the logs
        for entry in map(json.loads, log.splitlines()):
            if entry["url"].startswith("https://api.github.com/"):
                self.assertIn("Bearer secret-token-value", entry["config"])
            else:
                self.assertNotIn("secret-token-value", entry["config"])
            self.assertNotIn("secret-token-value", " ".join(entry["args"]))
        self.assertNotIn("secret-token-value", r.stdout + r.stderr)

    def test_no_matching_run_or_artifact_fails(self):
        for runs in ([], [dict(self.RUN, display_title="build x")], [dict(self.RUN, conclusion="failure")]):
            r, names, _ = self.run_fetch(runs, self.ARTS, self.BLOBS)
            self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
            self.assertIn("no successful dispatch run", r.stdout)
        r, _, _ = self.run_fetch([self.RUN], [a for a in self.ARTS if a["name"] != "draft-kit"], self.BLOBS)
        self.assertEqual(r.returncode, 1)
        self.assertIn("artifact draft-kit", r.stdout)
        expired = [dict(a, expired=True) for a in self.ARTS]
        r, _, _ = self.run_fetch([self.RUN], expired, self.BLOBS)
        self.assertEqual(r.returncode, 1)

    def test_a_hostile_artifact_url_is_not_followed(self):
        arts = [dict(a, archive_download_url="https://evil.example/zip") for a in self.ARTS]
        r, _, log = self.run_fetch([self.RUN], arts, self.BLOBS)
        self.assertEqual(r.returncode, 1)
        self.assertNotIn("evil.example", log)

    def test_an_odd_member_name_is_refused(self):
        blobs = {"11": {"SHA256SUMS": "x\n"}, "12": {"-rf": "e"}}
        r, _, _ = self.run_fetch([self.RUN], self.ARTS, blobs)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn("unexpected entry", r.stdout)

    def test_a_missing_token_file_fails_cleanly(self):
        for token in ("", "has space", "a\"b"):
            r, _, log = self.run_fetch([self.RUN], self.ARTS, self.BLOBS, token=token)
            self.assertEqual(r.returncode, 1, token)
            self.assertEqual(log, "", token)   # nothing was sent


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
