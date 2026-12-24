"""Rehearsals of release.yml's dispatch arm against a fake `gh` (rehearsal.py, fake_gh.py): the `preflight` job, the
`draft` job (kit draft, then player draft, never undrafted, never latest) and every refusal.

The `run:` scripts are taken out of the YAML and run with bash -eo pipefail, so what is rehearsed is what GitHub runs,
except that the heavy kit check (check_kit.py) is a stub and the network is the fake. Needs jq, tar, zstd, unzip."""

import base64
import hashlib
from pathlib import Path
import re
import shutil
import unittest

from tools.release.tests import rehearsal
from tools.release.tests.test_release_check import (APPIMAGE, EXE, KIT_FIXED, SYN_SHA, build_set, need_tools,
                                                    scratch_dir)

KIT_TAG = f"kit-{SYN_SHA}"
TAG = "v0.2.0"


def release_of(state, tag):
    return next((r for r in state["releases"] if r["tag_name"] == tag), None)


def asset_names(rel):
    return sorted(a["name"] for a in rel["assets"])


def asset(rel, name):
    return base64.b64decode(next(a["data"] for a in rel["assets"] if a["name"] == name))


def need_rehearsal_tools():
    need_tools()
    if rehearsal.yaml is None:
        raise unittest.SkipTest("PyYAML is missing")


class DraftBase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        need_rehearsal_tools()
        scratch_dir(cls)
        cls.release = cls.scratch / "release"
        build_set(cls.release)

    def rehearse(self, **kw):
        kw.setdefault("event", "workflow_dispatch")
        kw.setdefault("sha", SYN_SHA)
        rh = rehearsal.Rehearsal(self, "release.yml", **kw)
        assets = rh.workspace / "kit-assets"
        assets.mkdir()
        for d in ("player", "kit"):
            for p in (self.release / d).iterdir():
                if p.name != "SHA256SUMS":   # the job writes it itself
                    shutil.copy(p, assets / p.name)
        return rh

    def writes(self, rh):
        """Every call that changes anything: ('create', tag) and ('patch', ...)/('delete', ...)."""
        out = []
        for line in rh.calls():
            m = re.match(r"release create (\S+)", line)
            if m:
                out.append(("create", m.group(1)))
            elif re.match(r"api .*-X (PATCH|POST|PUT|DELETE)", line) or line.startswith("release delete") \
                    or line.startswith("release edit") or line.startswith("release upload"):
                out.append(("other", line))
        return out


class Preflight(DraftBase):
    def check(self, rh):
        return rh.run_job("preflight")

    def refused(self, rh, text):
        failed = rh.failed(self.check(rh))
        self.assertIsNotNone(failed, "the dispatch was not refused")
        self.assertIn(text, failed[1].stderr)
        self.assertEqual(self.writes(rh), [])

    def test_free_names_on_the_head_of_main_pass(self):
        rh = self.rehearse()
        results = self.check(rh)
        self.assertIsNone(rh.failed(results), [(n, getattr(r, "stderr", r)) for n, r in results])
        self.assertIn("draft_check: ok", results[-1][1].stdout)

    def test_the_version_must_be_x_y_z(self):
        for bad in ("", "1", "1.2", "v1.2.3", "1.2.3-rc1", "1.2.3.4", "01.2.x", " 1.2.3", "1.2.3\n", "$(id).0.0", "1.2.3;x"):
            rh = self.rehearse(version=bad)
            failed = rh.failed(self.check(rh))
            self.assertIsNotNone(failed, repr(bad))
            self.assertEqual(self.writes(rh), [], repr(bad))

    def test_not_dispatched_from_main(self):
        rh = self.rehearse(ref="refs/heads/other")
        self.refused(rh, "not from main")

    def test_not_a_tag_ref(self):
        rh = self.rehearse(ref="refs/tags/v0.2.0")
        self.refused(rh, "not from main")

    def test_commit_is_not_the_head_of_main(self):
        rh = self.rehearse()
        rh.reload()
        rh.state["heads"]["main"] = "cd" * 20
        rh.save()
        self.refused(rh, "is not main's head")

    def test_main_head_unreadable_is_a_refusal(self):
        rh = self.rehearse()
        rh.set_fail("git/ref/heads/main")
        self.refused(rh, "main's head could not be read")

    def test_version_tag_exists_as_published_or_draft_release_or_git_tag(self):
        for kind in ("published", "draft", "git tag"):
            rh = self.rehearse()
            if kind == "git tag":
                rh.add_tag(TAG, "1" * 40)
            else:
                rh.add_release(TAG, draft=(kind == "draft"), prerelease=False, assets=[(EXE, b"x")],
                               tag_commit=None if kind == "draft" else "1" * 40)
            self.refused(rh, f"{TAG} already exists")

    def test_kit_tag_exists_as_published_or_draft_release_or_git_tag(self):
        for kind in ("published", "draft", "git tag"):
            rh = self.rehearse()
            if kind == "git tag":
                rh.add_tag(KIT_TAG, SYN_SHA)
            else:
                rh.add_release(KIT_TAG, draft=(kind == "draft"), assets=[("SHA256SUMS", b"x")],
                               tag_commit=None if kind == "draft" else SYN_SHA)
            self.refused(rh, f"{KIT_TAG} already exists")

    def test_an_existing_other_version_does_not_matter(self):
        rh = self.rehearse()
        rh.add_release("v0.1.0", prerelease=False, assets=[(EXE, b"x")], tag_commit="1" * 40)
        self.assertIsNone(rh.failed(self.check(rh)))

    def test_api_errors_and_cut_off_answers_are_refusals_not_absence(self):
        rh = self.rehearse()
        rh.set_fail("releases?per_page")
        self.refused(rh, "release list could not be read")
        rh = self.rehearse()
        rh.reload()
        rh.state["malformed"] = ["releases"]
        rh.save()
        self.refused(rh, "release list could not be read")
        rh = self.rehearse()
        rh.reload()
        rh.state["malformed"] = ["releases-shape"]
        rh.save()
        self.refused(rh, "release list could not be read")
        rh = self.rehearse()
        rh.set_fail("git/ref/tags/")
        self.refused(rh, "could not be looked up cleanly")


class Draft(DraftBase):
    def draft(self, rh, **kw):
        return rh.run_job("draft", **kw)

    def test_fresh_drafts_in_order_and_never_published(self):
        rh = self.rehearse()
        results = self.draft(rh)
        self.assertIsNone(rh.failed(results), [(n, getattr(r, "stderr", r)) for n, r in results])
        state = rh.reload()
        kit, player = release_of(state, KIT_TAG), release_of(state, TAG)
        # the kit draft: prerelease draft, ten assets, SHA256SUMS with eleven lines, never latest
        self.assertTrue(kit["draft"])
        self.assertTrue(kit["prerelease"])
        self.assertEqual(kit["target_commitish"], SYN_SHA)
        self.assertEqual(asset_names(kit), sorted(KIT_FIXED + ["SHA256SUMS"]))
        self.assertEqual(len(asset(kit, "SHA256SUMS").decode().splitlines()), 11)
        # the player draft: a draft (not a prerelease: publish.sh marks it latest), exactly the two launchers
        self.assertTrue(player["draft"])
        self.assertFalse(player["prerelease"])
        self.assertEqual(player["target_commitish"], SYN_SHA)
        self.assertEqual(asset_names(player), sorted([EXE, APPIMAGE]))
        sums = asset(kit, "SHA256SUMS").decode()
        for name in (EXE, APPIMAGE):
            self.assertIn(f"{hashlib.sha256(asset(player, name)).hexdigest()}  {name}\n", sums)
        for needle in (SYN_SHA, KIT_TAG, "0.2.0", hashlib.sha256(asset(player, EXE)).hexdigest()):
            self.assertIn(needle, player["body"])
        # nothing public: no tags, no latest, no published_at, and the only writes are the two creations, kit first
        self.assertEqual(state["tags"], {})
        self.assertIsNone(state["latest"])
        self.assertIsNone(kit["published_at"])
        self.assertIsNone(player["published_at"])
        self.assertEqual(self.writes(rh), [("create", KIT_TAG), ("create", TAG)])
        log = "\n".join(rh.calls())
        self.assertIn("--prerelease --latest=false --draft", log)
        self.assertIn(f"--target {SYN_SHA}", log)
        self.assertNotIn("draft=false", log)
        self.assertNotIn("make_latest", log)

    def test_the_gate_artifacts_are_the_drafts_files(self):
        rh = self.rehearse()
        self.assertIsNone(rh.failed(self.draft(rh)))
        state = rh.reload()
        stage = rh.temp / "draft-artifacts"
        for tag, d in ((KIT_TAG, "kit"), (TAG, "player")):
            rel = release_of(state, tag)
            self.assertEqual(sorted(p.name for p in (stage / d).iterdir()), asset_names(rel))
            for p in (stage / d).iterdir():
                self.assertEqual(p.read_bytes(), asset(rel, p.name), p.name)

    def test_licence_review_not_cleared_creates_nothing(self):
        rh = self.rehearse()
        docs = rh.workspace / "docs/release.md"
        docs.write_text(docs.read_text().replace("Publication status: cleared", "Publication status: open"))
        self.assertIsNotNone(rh.failed(self.draft(rh)))
        self.assertEqual(self.writes(rh), [])

    def test_missing_launcher_or_kit_file_creates_nothing(self):
        for name in (APPIMAGE, EXE, "ffmpeg-8.1.4.tar.xz", "fo2-kit-win-x64.zip"):
            rh = self.rehearse()
            (rh.workspace / "kit-assets" / name).unlink()
            self.assertIsNotNone(rh.failed(self.draft(rh)), name)
            self.assertEqual(self.writes(rh), [], name)

    def test_manifest_of_another_commit_creates_nothing(self):
        rh = self.rehearse(sha="12" * 20)
        self.assertIsNotNone(rh.failed(self.draft(rh)))
        self.assertEqual(self.writes(rh), [])

    def test_the_draft_job_refuses_again_before_its_first_write(self):
        # the preflight passed long ago; meanwhile someone made v0.2.0, kit-<commit>, or moved main
        for setup, text in ((lambda rh: rh.add_release(TAG, draft=True, prerelease=False), f"{TAG} already exists"),
                            (lambda rh: rh.add_tag(KIT_TAG, SYN_SHA), f"{KIT_TAG} already exists")):
            rh = self.rehearse()
            self.assertIsNone(rh.failed(rh.run_job("preflight")))
            setup(rh)
            failed = rh.failed(self.draft(rh))
            self.assertIsNotNone(failed)
            self.assertIn(text, failed[1].stderr)
            self.assertEqual(self.writes(rh), [])
        rh = self.rehearse()
        rh.reload()
        rh.state["heads"]["main"] = "ef" * 20
        rh.save()
        failed = rh.failed(self.draft(rh))
        self.assertIn("is not main's head", failed[1].stderr)
        self.assertEqual(self.writes(rh), [])

    def test_a_kit_draft_with_a_wrong_upload_stops_before_the_player_draft(self):
        rh = self.rehearse()
        rh.reload()
        rh.state["corrupt"] = [KIT_TAG]
        rh.save()
        results = self.draft(rh)
        self.assertEqual(rh.failed(results)[0], "Create the kit draft and check it")
        self.assertEqual(self.writes(rh), [("create", KIT_TAG)])
        self.assertTrue(release_of(rh.reload(), KIT_TAG)["draft"])

    def test_a_player_draft_with_a_wrong_upload_stays_a_draft(self):
        rh = self.rehearse()
        rh.reload()
        rh.state["corrupt"] = [TAG]
        rh.save()
        results = self.draft(rh)
        self.assertEqual(rh.failed(results)[0], "Create the player draft and check it")
        state = rh.reload()
        self.assertTrue(release_of(state, TAG)["draft"])
        self.assertTrue(release_of(state, KIT_TAG)["draft"])
        self.assertEqual(state["tags"], {})
        self.assertNotIn("PATCH", "\n".join(rh.calls()))

    def test_a_failed_creation_leaves_no_other_release(self):
        rh = self.rehearse()
        rh.set_fail(f"release create {TAG}")
        results = self.draft(rh)
        self.assertEqual(rh.failed(results)[0], "Create the player draft and check it")
        state = rh.reload()
        self.assertIsNone(release_of(state, TAG))
        self.assertTrue(release_of(state, KIT_TAG)["draft"])


if __name__ == "__main__":
    unittest.main()
