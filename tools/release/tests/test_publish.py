"""tools/release/publish.sh against the fake gh (fake_gh.py) and a real `minisign` with throw-away keys.

The script is for the maintainer; here it runs only against the fake GitHub in a scratch directory. The published
AppImage's `--check-update` is replaced by a stub through FO2_PUBLISH_RUN. Skips itself without jq, tar, zstd, unzip or
minisign."""

import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

from tools.release.tests import rehearsal
from tools.release.tests.test_draft_workflow import KIT_TAG, TAG, asset, asset_names, release_of
from tools.release.tests.test_release_check import APPIMAGE, EXE, KIT_FIXED, SYN_SHA, build_set, need_tools, scratch_dir

ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "tools/release/publish.sh"
SUMMARY = "update: none (same commit)"


class Publish(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        need_tools()
        if shutil.which("minisign") is None or rehearsal.yaml is None:
            raise unittest.SkipTest("minisign or PyYAML is missing")
        scratch_dir(cls)
        cls.release = cls.scratch / "release"
        build_set(cls.release)
        cls.keys = cls.scratch / "keys"
        cls.keys.mkdir()
        cls.pub, cls.key = cls.make_key("good")
        cls.other_pub, cls.other_key = cls.make_key("other")

    @classmethod
    def make_key(cls, name):
        pub, sec = cls.keys / f"{name}.pub", cls.keys / f"{name}.key"
        subprocess.run(["minisign", "-G", "-W", "-f", "-p", str(pub), "-s", str(sec)], check=True, capture_output=True)
        return pub, sec

    def setUp(self):
        # the fake GitHub holds the two drafts exactly as the workflow creates them (a Rehearsal supplies gh and the state)
        self.rh = rehearsal.Rehearsal(self, "release.yml", sha=SYN_SHA, event="workflow_dispatch")
        kit_assets = [(p.name, p.read_bytes()) for p in sorted((self.release / "kit").iterdir())]
        player_assets = [(p.name, p.read_bytes()) for p in sorted((self.release / "player").iterdir())]
        self.rh.add_release(KIT_TAG, draft=True, prerelease=True, assets=kit_assets)
        self.rh.add_release(TAG, draft=True, prerelease=False, assets=player_assets)
        self.stub = self.rh.dir / "run-stub"
        self.stub.write_text('#!/bin/sh\n# stands in for `env -i ...`: drops the env arguments, answers like the launcher\n'
                             'echo "$STUB_ANSWER"\n')
        self.stub.chmod(self.stub.stat().st_mode | stat.S_IXUSR)

    def publish(self, answer="yes\n", key=None, pub=None, version="0.2.0", launcher=SUMMARY, extra_env=None):
        env = self.rh.base_env()
        env.update({"FO2_RELEASE_REPO": "owner/repo", "FO2_MINISIGN_KEY": str(key or self.key),
                    "FO2_MINISIGN_PUB": str(pub or self.pub), "FO2_PUBLISH_RUN": str(self.stub), "STUB_ANSWER": launcher,
                    "TMPDIR": str(self.rh.temp), "HOME": str(self.rh.dir)})
        env.update(extra_env or {})
        return subprocess.run(["bash", str(SCRIPT), version], input=answer, capture_output=True, text=True, env=env)

    def writes(self):
        return [l for l in self.rh.calls() if l.startswith("release upload") or "-X PATCH" in l or l.startswith("release create")
                or l.startswith("release delete") or l.startswith("release edit")]

    def assertNothingWritten(self, r, code=1):
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        self.assertEqual(self.writes(), [], r.stdout + r.stderr)

    def test_signs_checks_and_publishes_in_order(self):
        r = self.publish()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        state = self.rh.reload()
        kit, player = release_of(state, KIT_TAG), release_of(state, TAG)
        self.assertFalse(kit["draft"])
        self.assertTrue(kit["prerelease"])
        self.assertEqual(asset_names(kit), sorted(KIT_FIXED + ["SHA256SUMS", "SHA256SUMS.minisig"]))
        self.assertFalse(player["draft"])
        self.assertFalse(player["prerelease"])
        self.assertEqual(state["latest"], TAG)
        self.assertEqual(state["tags"][KIT_TAG]["sha"], SYN_SHA)
        self.assertEqual(state["tags"][TAG]["sha"], SYN_SHA)
        self.assertLess(kit["published_at"], player["published_at"])
        # the signature verifies over the SHA256SUMS bytes with the public key
        work = self.rh.dir / "verify"
        work.mkdir()
        (work / "SHA256SUMS").write_bytes(asset(kit, "SHA256SUMS"))
        (work / "SHA256SUMS.minisig").write_bytes(asset(kit, "SHA256SUMS.minisig"))
        subprocess.run(["minisign", "-V", "-p", str(self.pub), "-m", str(work / "SHA256SUMS"),
                        "-x", str(work / "SHA256SUMS.minisig"), "-q"], check=True)
        # the order of the writes: upload, publish kit, publish player (the launcher check came last)
        w = self.writes()
        self.assertEqual([x.split()[1] if x.startswith("release") else "patch" for x in w], ["upload", "patch", "patch"])
        self.assertIn(f"upload {KIT_TAG}", w[0])
        self.assertIn("make_latest=false", w[1])
        self.assertIn("make_latest=true", w[2])
        self.assertIn("Every step stops on the first error", r.stdout)
        self.assertIn("are public, signed and checked", r.stdout)

    def test_asks_once_and_a_no_writes_nothing(self):
        for answer in ("no\n", "", "y\n", "YES\n"):
            self.assertNothingWritten(self.publish(answer=answer))

    def test_the_wrong_secret_key_is_caught_before_the_upload(self):
        r = self.publish(key=self.other_key)
        self.assertNothingWritten(r)
        self.assertIn("does not verify", r.stderr)

    def test_a_bad_signature_never_reaches_the_undraft(self):
        # a signer that produces a signature over other bytes: the local verification stops it before any write
        shim = self.rh.dir / "shim"
        shim.mkdir()
        real = shutil.which("minisign")
        script = shim / "minisign"
        script.write_text(f'#!/bin/bash\nif [[ $1 == -S ]]; then\n  args=("$@"); for i in "${{!args[@]}}"; do\n'
                          f'    [[ ${{args[i]}} == -m ]] && {{ echo tampered > "$0.dat"; args[i+1]="$0.dat"; }}\n  done\n'
                          f'  exec {real} "${{args[@]}}"\nfi\nexec {real} "$@"\n')
        script.chmod(script.stat().st_mode | stat.S_IXUSR)
        r = self.publish(extra_env={"PATH": f"{shim}:{self.rh.base_env()['PATH']}"})
        self.assertNothingWritten(r)
        self.assertIn("does not verify", r.stderr)

    def test_a_tampered_draft_stops_before_signing(self):
        state = self.rh.reload()
        kit = release_of(state, KIT_TAG)
        for a in kit["assets"]:
            if a["name"] == "fo2-kit-linux-x64-LICENSES.txt":
                import base64
                a["data"] = base64.b64encode(b"changed").decode()
        self.rh.save()
        r = self.publish()
        self.assertNothingWritten(r)
        self.assertIn("release_check.sh refused the drafts", r.stderr)

    def test_a_draft_with_a_missing_or_extra_asset(self):
        state = self.rh.reload()
        release_of(state, TAG)["assets"].pop()
        self.rh.save()
        self.assertNothingWritten(self.publish())
        self.setUp()
        state = self.rh.reload()
        kit = release_of(state, KIT_TAG)
        kit["assets"].append(dict(kit["assets"][0], id=9999, name="notes.txt"))
        self.rh.save()
        self.assertNothingWritten(self.publish())

    def test_refuses_without_the_drafts_or_with_published_releases(self):
        self.assertNothingWritten(self.publish(version="0.3.0"))
        state = self.rh.reload()
        release_of(state, TAG)["draft"] = False
        self.rh.save()
        self.assertNothingWritten(self.publish())
        self.setUp()
        state = self.rh.reload()
        state["releases"] = [r for r in state["releases"] if r["tag_name"] != KIT_TAG]
        self.rh.save()
        self.assertNothingWritten(self.publish())

    def test_refuses_when_a_git_tag_exists(self):
        self.rh.add_tag(KIT_TAG, SYN_SHA)
        self.assertNothingWritten(self.publish())

    def test_an_already_signed_draft_is_refused(self):
        self.assertEqual(self.publish().returncode, 0)
        # signed and public: the drafts are gone, a second run has nothing to do
        r = self.publish()
        self.assertEqual(r.returncode, 1)
        self.assertEqual(len([w for w in self.writes() if "upload" in w]), 1)

    def test_the_upload_failing_stops_before_the_undraft(self):
        self.rh.set_fail("release upload")
        r = self.publish()
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertFalse([w for w in self.writes() if "-X PATCH" in w])
        state = self.rh.reload()
        self.assertTrue(release_of(state, KIT_TAG)["draft"])
        self.assertTrue(release_of(state, TAG)["draft"])

    def test_the_kit_publication_failing_leaves_the_player_draft(self):
        self.rh.set_fail("-X PATCH")
        r = self.publish()
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertTrue(release_of(self.rh.reload(), TAG)["draft"])
        self.assertIn("nothing else is public", r.stderr)

    def test_a_wrong_launcher_answer_fails_after_publication_and_says_so(self):
        for answer in ("update: unavailable (offline)", "update: available v9.9.9 " + "1" * 40, ""):
            self.setUp()
            r = self.publish(launcher=answer)
            self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
            self.assertIn("IS PUBLIC", r.stderr)

    def test_usage_and_missing_things(self):
        for argv in ([], ["0.2"], ["v0.2.0"], ["0.2.0", "x"]):
            r = subprocess.run(["bash", str(SCRIPT), *argv], capture_output=True, text=True, input="yes\n")
            self.assertEqual(r.returncode, 2, argv)
        r = self.publish(key=self.keys / "nope.key")
        self.assertEqual(r.returncode, 2)
        self.assertEqual(self.writes(), [])

    def test_not_logged_in(self):
        state = self.rh.reload()
        state["malformed"] = ["no-auth"]
        self.rh.save()
        self.assertNothingWritten(self.publish())


if __name__ == "__main__":
    unittest.main()
