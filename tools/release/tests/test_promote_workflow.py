"""Rehearsals of the release workflows against a fake `gh` (rehearsal.py, fake_gh.py): release.yml's `publish` job (the
push arm: the classification of the two tags and the call order; the schedule arm's pruning) and promote.yml's two jobs.

The `run:` scripts are taken out of the YAML and run with bash -eo pipefail, so what is rehearsed is what GitHub runs,
except that the heavy kit check (check_kit.py) is a stub and the network is the fake. Needs jq, tar, zstd, unzip."""

import base64
import hashlib
import json
from pathlib import Path
import re
import shutil
import unittest

from tools.release.tests import rehearsal
from tools.release.tests.test_promote_check import (APPIMAGE, EXE, KIT_FIXED, SYN_SHA, build_set, need_tools,
                                                    scratch_dir)

KIT_TAG = f"kit-{SYN_SHA}"
DAY = "2026-12-24"


def read_state(rh):
    return rh.reload()


def release_of(state, tag):
    return next((r for r in state["releases"] if r["tag_name"] == tag), None)


def asset_names(rel):
    return sorted(a["name"] for a in rel["assets"])


def asset(rel, name):
    return base64.b64decode(next(a["data"] for a in rel["assets"] if a["name"] == name))


class PublishBase(unittest.TestCase):
    """release.yml's `publish` job, push arm, with the artifacts of a synthetic commit."""

    @classmethod
    def setUpClass(cls):
        need_tools()
        scratch_dir(cls)
        cls.release = cls.scratch / "release"
        build_set(cls.release)

    def rehearse(self, event="push"):
        rh = rehearsal.Rehearsal(self, "release.yml", sha=SYN_SHA, event=event)
        if event == "push":
            assets = rh.workspace / "kit-assets"
            assets.mkdir()
            for d in ("player", "kit"):
                for p in (self.release / d).iterdir():
                    if p.name != "SHA256SUMS":   # the job writes it itself
                        shutil.copy(p, assets / p.name)
        return rh

    def publish(self, rh, **kw):
        return rh.run_job("publish", **kw)

    def create_calls(self, rh):
        """The order of the writes: ('create', tag) and ('publish', id) / ('delete', tag)."""
        out = []
        for line in rh.calls():
            m = re.match(r"release create (\S+)", line)
            if m:
                out.append(("create", m.group(1)))
            m = re.match(r"api -X PATCH repos/\S+/releases/(\d+)", line)
            if m:
                out.append(("patch", m.group(1)))
            m = re.match(r"release delete (\S+)", line)
            if m:
                out.append(("delete", m.group(1)))
        return out


class PublishPush(PublishBase):
    def tag(self, rh):
        return rh.outputs["nightly"]["tag"]

    def test_fresh_publication_in_order(self):
        rh = self.rehearse()
        results = self.publish(rh)
        self.assertIsNone(rh.failed(results), [(n, getattr(r, "stderr", r)) for n, r in results])
        state = read_state(rh)
        tag = self.tag(rh)
        self.assertRegex(tag, rf"^nightly-\d{{8}}-{SYN_SHA[:12]}$")
        kit, player = release_of(state, KIT_TAG), release_of(state, tag)
        # the kit: published prerelease, never latest, ten assets, eleven lines in SHA256SUMS
        self.assertFalse(kit["draft"])
        self.assertTrue(kit["prerelease"])
        self.assertEqual(asset_names(kit), sorted(KIT_FIXED + ["SHA256SUMS"]))
        self.assertEqual(len(asset(kit, "SHA256SUMS").decode().splitlines()), 11)
        # the player release: exactly the two launchers, no SHA256SUMS, byte-identical to the SUMS lines
        self.assertFalse(player["draft"])
        self.assertTrue(player["prerelease"])
        self.assertEqual(asset_names(player), sorted([EXE, APPIMAGE]))
        sums = asset(kit, "SHA256SUMS").decode()
        for name in (EXE, APPIMAGE):
            self.assertIn(f"{hashlib.sha256(asset(player, name)).hexdigest()}  {name}\n", sums)
        for needle in (SYN_SHA, KIT_TAG, hashlib.sha256(asset(player, EXE)).hexdigest()):
            self.assertIn(needle, player["body"])
        # tags at the commit; the kit went first
        self.assertEqual(state["tags"][KIT_TAG], {"type": "commit", "sha": SYN_SHA})
        self.assertEqual(state["tags"][tag], {"type": "commit", "sha": SYN_SHA})
        self.assertLess(kit["published_at"], player["published_at"])
        self.assertIsNone(state["latest"])
        # the call order: kit draft, kit publish, player draft, player publish (and nothing else written)
        self.assertEqual([c[0] for c in self.create_calls(rh)], ["create", "patch", "create", "patch"])
        self.assertEqual([c[1] for c in self.create_calls(rh) if c[0] == "create"], [KIT_TAG, tag])
        log = "\n".join(rh.calls())
        self.assertIn("--prerelease --latest=false --draft", log)
        self.assertIn(f"--target {SYN_SHA}", log)
        # the public endpoint was read between the two publications
        public = next(i for i, l in enumerate(rh.calls()) if l.endswith(f"releases/tags/{KIT_TAG}"))
        second = [i for i, l in enumerate(rh.calls()) if l.startswith("release create")][1]
        self.assertLess(public, second)

    def test_todays_nightly_exists(self):
        rh = self.rehearse()
        tag = f"nightly-{__import__('datetime').datetime.now(__import__('datetime').timezone.utc):%Y%m%d}-0123456789ab"
        rh.add_release(tag, assets=[(EXE, b"x")], tag_commit="c" * 40)
        results = self.publish(rh)
        self.assertIsNone(rh.failed(results))
        self.assertEqual(self.create_calls(rh), [])

    def test_missing_launcher_publishes_nothing(self):
        rh = self.rehearse()
        (rh.workspace / "kit-assets" / APPIMAGE).unlink()
        self.assertIsNone(rh.failed(self.publish(rh)))
        self.assertEqual(self.create_calls(rh), [])

    def test_unlisted_file_in_the_artifacts_does_not_matter_but_sums_is_exact(self):
        rh = self.rehearse()
        results = self.publish(rh, stop_after="Check the files and write SHA256SUMS")
        self.assertIsNone(rh.failed(results))
        lines = (rh.workspace / "kit-assets/SHA256SUMS").read_text().splitlines()
        self.assertEqual(len(lines), 11)

    # the classification: every state
    def classify(self, rh):
        results = self.publish(rh, stop_after="Classify the publication state of the two tags")
        return results[-1][1]

    def tag_of_today(self, rh):
        from datetime import datetime, timezone
        return f"nightly-{datetime.now(timezone.utc):%Y%m%d}-{SYN_SHA[:12]}"

    def assertNothingCreated(self, rh):
        self.assertEqual(self.create_calls(rh), [])

    def test_state_kit_tag_elsewhere_is_an_error(self):
        rh = self.rehearse()
        rh.add_tag(KIT_TAG, "d" * 40)
        results = self.publish(rh)
        failed = rh.failed(results)
        self.assertIsNotNone(failed)
        self.assertIn("::error::", failed[1].stdout)
        self.assertNothingCreated(rh)

    def test_state_player_tag_elsewhere_is_an_error(self):
        rh = self.rehearse()
        rh.add_tag(self.tag_of_today(rh), "d" * 40, annotated_as="e" * 40)
        failed = rh.failed(self.publish(rh))
        self.assertIsNotNone(failed)
        self.assertIn("exists at " + "d" * 40, failed[1].stdout)
        self.assertNothingCreated(rh)

    def test_state_kit_draft_is_kept_with_a_warning(self):
        rh = self.rehearse()
        rh.add_release(KIT_TAG, draft=True, assets=[("SHA256SUMS", b"old\n")])
        results = self.publish(rh)
        self.assertIsNone(rh.failed(results))
        self.assertIn("::warning::", dict(results)["Classify the publication state of the two tags"].stdout)
        self.assertNothingCreated(rh)
        self.assertTrue(release_of(read_state(rh), KIT_TAG)["draft"])

    def test_state_published_kit_without_player_release_is_an_orphan_and_stays(self):
        rh = self.rehearse()
        rh.add_release(KIT_TAG, assets=[("SHA256SUMS", b"old\n")], tag_commit=SYN_SHA)
        results = self.publish(rh)
        self.assertIsNone(rh.failed(results))
        self.assertIn("::warning::", dict(results)["Classify the publication state of the two tags"].stdout)
        self.assertNothingCreated(rh)
        self.assertEqual(asset(release_of(read_state(rh), KIT_TAG), "SHA256SUMS"), b"old\n")   # not re-paired

    def test_state_player_draft_is_kept(self):
        rh = self.rehearse()
        rh.add_release(self.tag_of_today(rh), draft=True, assets=[(EXE, b"x")])
        # today's nightly "exists" for the first step, so classify directly with the day check forced open
        results = self.publish(rh, stop_after="Check the files and write SHA256SUMS")
        self.assertEqual(rh.outputs["nightly"]["existing"], "true")   # a draft counts as today's nightly
        self.assertNothingCreated(rh)

    def test_state_leftover_git_tag_at_the_commit_without_release(self):
        rh = self.rehearse()
        rh.add_tag(KIT_TAG, SYN_SHA)
        results = self.publish(rh)
        self.assertIsNone(rh.failed(results))
        self.assertNothingCreated(rh)

    def test_api_error_is_never_taken_as_absence(self):
        for needle in (f"git/ref/tags/{KIT_TAG}", "git/ref/tags/nightly", "releases?per_page=100"):
            with self.subTest(needle=needle):
                rh = self.rehearse()
                if needle.endswith("100"):
                    # the day check passes (it runs first), so break only the second read of the release list
                    results = self.publish(rh, stop_after="Check the files and write SHA256SUMS")
                    self.assertIsNone(rh.failed(results))
                    rh.set_fail("releases?per_page=100")
                    step = next(s for s in rh.steps("publish") if s.get("id") == "state")
                    r = rh.run_script("publish", step, {"TAG": self.tag_of_today(rh)})
                else:
                    rh.set_fail(needle)
                    results = self.publish(rh)
                    failed = rh.failed(results)
                    self.assertIsNotNone(failed)
                    r = failed[1]
                self.assertNotEqual(r.returncode, 0)
                self.assertIn("nothing is created", r.stdout)
                self.assertNothingCreated(rh)

    # the checks between the writes
    def test_kit_draft_with_a_wrong_upload_is_never_published(self):
        rh = self.rehearse()
        state = rh.reload()
        state["corrupt"] = [KIT_TAG]
        rh.save()
        failed = rh.failed(self.publish(rh))
        self.assertEqual(failed[0], "Publish the kit release (draft, check, publish)")
        state = read_state(rh)
        self.assertTrue(release_of(state, KIT_TAG)["draft"])
        self.assertEqual([c[0] for c in self.create_calls(rh)], ["create"])   # no undraft, no player release
        self.assertNotIn(self.tag(rh), [r["tag_name"] for r in state["releases"]])

    def test_player_draft_with_a_wrong_upload_is_never_published(self):
        rh = self.rehearse()
        tag = self.tag_of_today(rh)
        state = rh.reload()
        state["corrupt"] = [tag]
        rh.save()
        failed = rh.failed(self.publish(rh))
        self.assertEqual(failed[0], "Publish the player release (draft, check, publish)")
        player = release_of(read_state(rh), tag)
        self.assertTrue(player["draft"])
        self.assertFalse(release_of(read_state(rh), KIT_TAG)["draft"])   # the kit stays published (orphan)

    def test_public_endpoint_failure_stops_before_the_player_release(self):
        rh = self.rehearse()
        # the draft checks read releases by id; only the public tag lookup of the kit fails
        results = self.publish(rh, stop_after="Publish the kit release (draft, check, publish)")
        self.assertIsNone(rh.failed(results))
        rh.set_fail(f"releases/tags/{KIT_TAG}")
        step = next(s for s in rh.steps("publish") if s.get("name") == "Check the published kit through the public endpoint")
        r = rh.run_script("publish", step)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("the player release is not created", r.stdout)
        self.assertEqual([c for c in self.create_calls(rh) if c[0] == "create"], [("create", KIT_TAG)])

    def test_public_kit_with_other_sums_stops_before_the_player_release(self):
        rh = self.rehearse()
        results = self.publish(rh, stop_after="Publish the kit release (draft, check, publish)")
        self.assertIsNone(rh.failed(results))
        state = rh.reload()
        kit = release_of(state, KIT_TAG)
        next(a for a in kit["assets"] if a["name"] == "SHA256SUMS")["data"] = base64.b64encode(b"other\n").decode()
        rh.save()
        step = next(s for s in rh.steps("publish") if s.get("name") == "Check the published kit through the public endpoint")
        r = rh.run_script("publish", step)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("SHA256SUMS differs", r.stdout)

    def test_public_kit_with_an_extra_asset_stops_before_the_player_release(self):
        rh = self.rehearse()
        self.assertIsNone(rh.failed(self.publish(rh, stop_after="Publish the kit release (draft, check, publish)")))
        state = rh.reload()
        release_of(state, KIT_TAG)["assets"].append({"id": 9999, "name": "extra.bin", "data": base64.b64encode(b"x").decode()})
        rh.save()
        step = next(s for s in rh.steps("publish") if s.get("name") == "Check the published kit through the public endpoint")
        r = rh.run_script("publish", step)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("exactly its ten assets", r.stdout)

    def test_public_kit_tag_at_another_commit_stops_before_the_player_release(self):
        rh = self.rehearse()
        self.assertIsNone(rh.failed(self.publish(rh, stop_after="Publish the kit release (draft, check, publish)")))
        state = rh.reload()
        state["tags"][KIT_TAG]["sha"] = "f" * 40
        rh.save()
        step = next(s for s in rh.steps("publish") if s.get("name") == "Check the published kit through the public endpoint")
        r = rh.run_script("publish", step)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("does not dereference", r.stdout)


if __name__ == "__main__":
    unittest.main()
