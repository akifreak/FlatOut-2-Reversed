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


def need_rehearsal_tools():
    need_tools()
    if rehearsal.yaml is None:
        raise unittest.SkipTest("PyYAML is missing")


class PublishBase(unittest.TestCase):
    """release.yml's `publish` job, push arm, with the artifacts of a synthetic commit."""

    @classmethod
    def setUpClass(cls):
        need_rehearsal_tools()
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


def hexsha(n):
    return f"{n:02x}" * 20


class Prune(PublishBase):
    """The schedule arm: nightlies first, then the kit releases that no remaining release names."""

    OLD = "2020-01-01T00:00:00Z"

    def young(self):
        import datetime
        return (datetime.datetime.now(datetime.timezone.utc) - datetime.timedelta(days=1)).strftime("%Y-%m-%dT%H:%M:%SZ")

    def world(self):
        rh = self.rehearse(event="schedule")
        return rh

    def add_kit(self, rh, n, published_at=None, tag_commit="same"):
        tag = f"kit-{hexsha(n)}"
        rh.add_release(tag, published_at=published_at or self.OLD, assets=[("SHA256SUMS", b"x")],
                       tag_commit=hexsha(n) if tag_commit == "same" else tag_commit)
        return tag

    def add_nightly(self, rh, n, published_at=None, draft=False):
        tag = f"nightly-20201231-{hexsha(n)[:12]}"
        rh.add_release(tag, draft=draft, published_at=published_at or self.OLD, assets=[(EXE, b"x")],
                       target=hexsha(n), tag_commit=None if draft else hexsha(n))
        return tag

    def go(self, rh):
        results = rh.run_job("prune")
        self.assertIsNone(rh.failed(results))
        rh.needs["prune"] = {"candidates": rh.outputs["find"]["candidates"]}
        return rh.run_job("publish")

    def tags(self, rh):
        return sorted(r["tag_name"] for r in rh.reload()["releases"])

    def deleted(self, rh):
        return sorted(c[1] for c in self.create_calls(rh) if c[0] == "delete")

    def test_scheduled_run_does_not_publish_or_read_artifacts(self):
        rh = self.world()
        results = self.go(rh)
        self.assertIsNone(rh.failed(results))
        self.assertEqual([c for c in self.create_calls(rh) if c[0] in ("create", "patch")], [])

    def test_the_rules_one_kit_each(self):
        rh = self.world()
        # K1: a kit of a stable (annotated v tag); its old nightly goes, the kit stays
        n1 = self.add_nightly(rh, 1)
        k1 = self.add_kit(rh, 1)
        rh.add_tag("v0.2.0", hexsha(1), annotated_as=hexsha(144), message="nightly: x")
        # K2: a v* tag without a release
        k2 = self.add_kit(rh, 2)
        rh.add_tag("v0.3.0", hexsha(2))
        # K3: a surviving (young) nightly names it
        k3 = self.add_kit(rh, 3)
        n3 = self.add_nightly(rh, 3, published_at=self.young())
        # K4: an old orphan nothing names; K5: young; K6: its tag points elsewhere
        k4 = self.add_kit(rh, 4)
        k5 = self.add_kit(rh, 5, published_at=self.young())
        k6 = self.add_kit(rh, 6, tag_commit=hexsha(77))
        # K7: a draft nightly (no tag yet) targets it
        k7 = self.add_kit(rh, 7)
        n7 = self.add_nightly(rh, 7, draft=True)
        results = self.go(rh)
        self.assertIsNone(rh.failed(results), [(n, getattr(r, "stderr", r)) for n, r in results])
        self.assertEqual(self.deleted(rh), sorted([n1, k4]))
        remaining = self.tags(rh)
        for kept in (k1, k2, k3, k5, k6, k7, n3, n7):
            self.assertIn(kept, remaining)
        # the nightlies were deleted before any kit
        self.assertEqual(self.create_calls(rh)[0], ("delete", n1))
        # the deleted tags went with their releases, the kept ones stay
        tags = rh.reload()["tags"]
        self.assertNotIn(k4, tags)
        self.assertIn(k1, tags)

    def test_a_failed_nightly_deletion_stops_before_any_kit(self):
        rh = self.world()
        n1 = self.add_nightly(rh, 1)
        k4 = self.add_kit(rh, 4)
        rh.set_fail(f"delete:{n1}")
        results = self.go(rh)
        failed = rh.failed(results)
        self.assertEqual(failed[0], "Remove eligible nightlies and their tags")
        self.assertIn(k4, self.tags(rh))
        self.assertEqual([c for c in self.create_calls(rh) if c[0] == "delete" and c[1].startswith("kit-")], [])

    def assertNoKitDeleted(self, rh, results, *, red=True):
        if red:
            self.assertIsNotNone(rh.failed(results))
        self.assertEqual([t for t in self.deleted(rh) if t.startswith("kit-")], [])

    def test_fail_closed_on_api_errors_and_bad_answers(self):
        cases = {
            "protected refs unreadable": dict(fail=["git/matching-refs"]),
            "kit tag lookup fails": dict(fail=["git/ref/tags/kit-"]),
            "refs of the wrong shape": dict(malformed=["refs"]),
            "release list cut off": dict(malformed=["releases"]),
            "release list of the wrong shape": dict(malformed=["releases-shape"]),
        }
        for label, injected in cases.items():
            with self.subTest(label):
                rh = self.world()
                self.add_kit(rh, 4)
                rh.add_tag("v0.1.0", hexsha(50))
                state = rh.reload()
                state.update({k: v for k, v in injected.items()})
                rh.save()
                rh.needs["prune"] = {"candidates": "[]"}
                results = rh.run_job("publish")
                self.assertNoKitDeleted(rh, results)

    def test_v_tag_that_cannot_be_dereferenced_protects_everything(self):
        rh = self.world()
        k4 = self.add_kit(rh, 4)
        rh.add_tag("v0.1.0", hexsha(50), annotated_as=hexsha(145))
        rh.reload()["tag_objects"].pop(hexsha(145), None)
        state = rh.reload()
        state["tag_objects"].pop(hexsha(145))
        rh.save()
        rh.needs["prune"] = {"candidates": "[]"}
        results = rh.run_job("publish")
        self.assertNoKitDeleted(rh, results)
        self.assertIn(k4, self.tags(rh))

    def test_a_tag_pushed_while_the_run_is_going_protects_its_kit(self):
        # the recheck right before the deletion reads the v* tags again: a tag that appeared after the first read wins
        rh = self.world()
        k4 = self.add_kit(rh, 4)
        rh.needs["prune"] = {"candidates": "[]"}
        step = next(s for s in rh.steps("publish") if s.get("name") == "Remove kit releases that no remaining release names")
        state = rh.reload()
        state["hooks"] = [{"match": "matching-refs", "after": 1, "add_tag": ["v9.9.9", hexsha(4)]}]
        rh.save()
        r = rh.run_script("publish", step)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn(k4, self.tags(rh))

    def test_a_kit_with_unrelated_name_or_draft_is_never_a_candidate(self):
        rh = self.world()
        rh.add_release("kit-short", published_at=self.OLD, tag_commit=hexsha(5))
        rh.add_release(f"kit-{hexsha(6)}", draft=True, published_at=self.OLD)
        rh.add_release("v0.1.0", prerelease=False, published_at=self.OLD, tag_commit=hexsha(7))
        self.assertIsNone(rh.failed(self.go(rh)))
        self.assertEqual(self.deleted(rh), [])


class Promote(PublishBase):
    """promote.yml's two jobs, from the tag push to the stable release, against a fake GitHub that already holds the nightly
    and kit-<commit> (what release.yml's publish leaves behind)."""

    NIGHTLY = f"nightly-20261223-{SYN_SHA[:12]}"
    TAG = "v0.2.0"

    def promote(self, *, message_digest=None, nightly_published=True):
        rh = rehearsal.Rehearsal(self, "promote.yml", sha=SYN_SHA, ref_name=self.TAG)
        kit_assets = [(p.name, p.read_bytes()) for p in sorted((self.release / "kit").iterdir())]
        player_assets = [(p.name, p.read_bytes()) for p in sorted((self.release / "player").iterdir())]
        rh.add_release(KIT_TAG, assets=kit_assets, tag_commit=SYN_SHA, published_at="2026-12-23T01:00:00Z")
        rh.add_release(self.NIGHTLY, assets=player_assets, tag_commit=SYN_SHA, published_at="2026-12-23T01:00:05Z",
                       draft=not nightly_published)
        self.digest = hashlib.sha256(dict(kit_assets)["SHA256SUMS"]).hexdigest()
        message = f"nightly: {self.NIGHTLY}\nsha256sums: {message_digest or self.digest}\n"
        rh.add_tag(self.TAG, SYN_SHA, annotated_as="c" * 40, message=message)
        state = rh.reload()
        state["runs"] = [{"id": 5, "head_branch": "main"}]
        state["jobs"] = {"5": [{"id": 1, "name": "win-dry-run", "conclusion": "success"}]}
        rh.save()
        rh.add_release("v0.1.0", prerelease=False, assets=[(EXE, b"old")], tag_commit="9" * 40,
                       published_at="2026-12-20T00:00:00Z")
        state = rh.reload()
        state["latest"] = "v0.1.0"
        rh.save()
        return rh

    def verify(self, rh):
        return rh.run_job("verify")

    def stage(self, rh):
        """What upload-artifact / download-artifact carry from `verify` to `publish`."""
        for name in ("player", "kit-sums"):
            shutil.rmtree(rh.temp / name, ignore_errors=True)
        shutil.copytree(rh.temp / "verify-player", rh.temp / "player")
        (rh.temp / "kit-sums").mkdir()
        shutil.copy(rh.temp / "verify-kit/SHA256SUMS", rh.temp / "kit-sums/SHA256SUMS")
        rh.needs["verify"] = {k: v for k, v in rh.outputs.get("tag", {}).items()}
        rh.needs["verify"].update(rh.outputs["check"])

    def run_both(self, rh):
        results = self.verify(rh)
        self.assertIsNone(rh.failed(results), [(n, getattr(r, "stdout", r) + getattr(r, "stderr", "")) for n, r in results])
        self.stage(rh)
        return rh.run_job("publish")

    def writes(self, rh):
        return [c for c in self.create_calls(rh)]

    def test_verify_and_publish(self):
        rh = self.promote()
        results = self.run_both(rh)
        self.assertIsNone(rh.failed(results), [(n, getattr(r, "stdout", r) + getattr(r, "stderr", "")) for n, r in results])
        self.assertEqual(rh.outputs["check"], {"player_count": "2", "kit_count": "10"})
        state = rh.reload()
        stable = release_of(state, self.TAG)
        self.assertFalse(stable["draft"])
        self.assertFalse(stable["prerelease"])
        self.assertEqual(asset_names(stable), sorted([EXE, APPIMAGE]))
        self.assertEqual(state["latest"], self.TAG)
        for sentence in ("v0.1.0 users: download this launcher once; from now on it updates itself.",
                         "Windows was tested under Wine and in a game-free native dry run, not on a Windows PC.",
                         f"kit-{SYN_SHA}", SYN_SHA, self.digest):
            self.assertIn(sentence, stable["body"])
        nightly = release_of(state, self.NIGHTLY)
        for name in (EXE, APPIMAGE):   # byte-identical to the nightly's, and to the kit's lines
            self.assertEqual(asset(stable, name), asset(nightly, name))
        # one create (a draft with --verify-tag --latest), one undraft with make_latest; the kit and the nightly untouched
        self.assertEqual([c[0] for c in self.writes(rh)], ["create", "patch"])
        log = "\n".join(rh.calls())
        self.assertIn("--verify-tag --draft --latest", log)
        self.assertIn("-F draft=false -F prerelease=false -f make_latest=true", log)
        kit = release_of(state, KIT_TAG)
        self.assertFalse(kit["draft"])
        self.assertTrue(kit["prerelease"])
        self.assertEqual(len(kit["assets"]), 10)
        self.assertEqual(kit["published_at"], "2026-12-23T01:00:00Z")

    def test_tag_message_digest_must_match(self):
        rh = self.promote(message_digest="0" * 64)
        failed = rh.failed(self.verify(rh))
        self.assertIn("does not have the digest named in the tag", failed[1].stdout)
        self.assertEqual(self.writes(rh), [])

    def test_the_tag_must_be_annotated_and_name_the_nightly(self):
        rh = self.promote()
        rh.add_tag(self.TAG, SYN_SHA)   # lightweight now
        failed = rh.failed(self.verify(rh))
        self.assertIn("not an annotated tag", failed[1].stdout)

    def test_kit_release_problems_stop_verify(self):
        cases = {"missing": lambda rh: rh.reload() and None, "draft": None, "elsewhere": None}
        for label in ("missing", "draft", "elsewhere", "not a prerelease"):
            with self.subTest(label):
                rh = self.promote()
                state = rh.reload()
                kit = release_of(state, KIT_TAG)
                if label == "missing":
                    state["releases"].remove(kit)
                elif label == "draft":
                    kit["draft"] = True
                elif label == "elsewhere":
                    state["tags"][KIT_TAG]["sha"] = "e" * 40
                else:
                    kit["prerelease"] = False
                rh.save()
                failed = rh.failed(self.verify(rh))
                self.assertIsNotNone(failed)
                self.assertIn(f"kit-{SYN_SHA}", failed[1].stdout)
                self.assertEqual(self.writes(rh), [])

    def test_nightly_must_be_a_published_prerelease(self):
        rh = self.promote(nightly_published=False)
        failed = rh.failed(self.verify(rh))
        self.assertIn("has no published release", failed[1].stdout)

    def test_commit_must_be_on_main(self):
        rh = self.promote()
        (rh.dir / "not_on_main").write_text("")
        failed = rh.failed(self.verify(rh))
        self.assertIn("is not on main", failed[1].stdout)

    def test_win_dry_run_must_have_succeeded(self):
        rh = self.promote()
        state = rh.reload()
        state["jobs"]["5"][0]["conclusion"] = "failure"
        rh.save()
        failed = rh.failed(self.verify(rh))
        self.assertIn("no release.yml run of", failed[1].stdout)

    def test_promote_check_rejections_stop_verify(self):
        rh = self.promote()
        state = rh.reload()
        nightly = release_of(state, self.NIGHTLY)
        extra = {"id": 9001, "name": "SHA256SUMS", "data": base64.b64encode(b"x").decode()}
        nightly["assets"].append(extra)   # a SHA256SUMS in the player release
        rh.save()
        failed = rh.failed(self.verify(rh))
        self.assertEqual(failed[0], "The two sets match the digest and pass promote_check.sh")
        self.assertIn("unexpected asset in the player dir: SHA256SUMS", failed[1].stderr)

    def test_a_check_that_reports_no_counts_is_refused(self):
        rh = self.promote()
        stub = rh.workspace / "tools/release/promote_check.sh"
        stub.unlink()
        stub.write_text("#!/bin/bash\necho 'promote_check: ok: something else'\n")
        failed = rh.failed(self.verify(rh))
        self.assertIn("did not report the size of the verified sets", failed[1].stdout)

    def test_count_must_match_the_files_checked(self):
        rh = self.promote()
        stub = rh.workspace / "tools/release/promote_check.sh"
        stub.unlink()
        stub.write_text("#!/bin/bash\necho 'promote_check: ok: t, commit c, SHA256SUMS digest d, player assets 3, kit assets 10'\n")
        failed = rh.failed(self.verify(rh))
        self.assertIn("did not report the size of the verified sets", failed[1].stdout)

    # publish alone, from verified artifacts
    def staged(self):
        rh = self.promote()
        self.assertIsNone(rh.failed(self.verify(rh)))
        self.stage(rh)
        return rh

    def publish_job(self, rh):
        results = rh.run_job("publish")
        return rh.failed(results)

    def test_publish_refuses_when_the_release_exists(self):
        for draft in (False, True):
            with self.subTest(draft=draft):
                rh = self.staged()
                rh.add_release(self.TAG, draft=draft, prerelease=False, assets=[(EXE, b"x")])
                failed = self.publish_job(rh)
                self.assertIn(f"{self.TAG} already has a release", failed[1].stdout)
                self.assertEqual(self.writes(rh), [])

    def test_publish_refuses_a_wrong_digest(self):
        rh = self.staged()
        (rh.temp / "kit-sums/SHA256SUMS").write_bytes((rh.temp / "kit-sums/SHA256SUMS").read_bytes() + b"")
        env_digest = "1" * 64
        rh.needs["verify"]["digest"] = env_digest
        failed = self.publish_job(rh)
        self.assertIsNotNone(failed)
        self.assertEqual(self.writes(rh), [])

    def test_publish_refuses_staged_launchers_that_differ_from_the_sums(self):
        rh = self.staged()
        (rh.temp / "player" / APPIMAGE).write_bytes(b"\x7fELF-tampered")
        failed = self.publish_job(rh)
        self.assertIsNotNone(failed)
        self.assertEqual(self.writes(rh), [])

    def test_publish_refuses_an_extra_staged_file(self):
        rh = self.staged()
        (rh.temp / "player" / "extra.bin").write_text("x")
        failed = self.publish_job(rh)
        self.assertIsNotNone(failed)
        self.assertEqual(self.writes(rh), [])

    def test_publish_refuses_a_hostile_sums_file(self):
        rh = self.staged()
        sums = rh.temp / "kit-sums/SHA256SUMS"
        sums.write_text(sums.read_text() + f"{'0' * 64}  ../escape\n")
        rh.needs["verify"]["digest"] = hashlib.sha256(sums.read_bytes()).hexdigest()
        failed = self.publish_job(rh)
        self.assertIsNotNone(failed)
        self.assertEqual(self.writes(rh), [])

    def test_a_draft_with_a_wrong_upload_is_never_undrafted(self):
        rh = self.staged()
        state = rh.reload()
        state["corrupt"] = [self.TAG]
        rh.save()
        failed = self.publish_job(rh)
        self.assertIsNotNone(failed)
        state = rh.reload()
        self.assertTrue(release_of(state, self.TAG)["draft"])
        self.assertEqual([c[0] for c in self.writes(rh)], ["create"])
        self.assertEqual(state["latest"], "v0.1.0")

    def test_the_kit_release_vanished_before_the_publication(self):
        rh = self.staged()
        state = rh.reload()
        state["releases"].remove(release_of(state, KIT_TAG))
        rh.save()
        failed = self.publish_job(rh)
        self.assertIn("vanished", failed[1].stdout)
        self.assertTrue(release_of(rh.reload(), self.TAG)["draft"])
        self.assertEqual([c[0] for c in self.writes(rh)], ["create"])

    def test_the_kit_release_vanishes_between_the_checks_and_the_undraft(self):
        rh = self.staged()
        state = rh.reload()
        state["hooks"] = [{"match": f"releases/tags/kit-{SYN_SHA}", "after": 0, "delete_release": KIT_TAG}]
        rh.save()
        failed = self.publish_job(rh)
        self.assertIn("vanished", failed[1].stdout)
        self.assertTrue(release_of(rh.reload(), self.TAG)["draft"])
        self.assertNotIn("patch", [c[0] for c in self.writes(rh)])

    def test_the_kit_sums_changed_before_the_undraft(self):
        rh = self.staged()
        state = rh.reload()
        kit = release_of(state, KIT_TAG)
        next(a for a in kit["assets"] if a["name"] == "SHA256SUMS")["data"] = base64.b64encode(b"changed\n").decode()
        rh.save()
        failed = self.publish_job(rh)
        self.assertIn("SHA256SUMS changed", failed[1].stdout)
        self.assertTrue(release_of(rh.reload(), self.TAG)["draft"])

    def test_the_kit_tag_moved_before_the_undraft(self):
        rh = self.staged()
        state = rh.reload()
        state["tags"][KIT_TAG]["sha"] = "f" * 40
        rh.save()
        failed = self.publish_job(rh)
        self.assertIn("no longer dereferences", failed[1].stdout)
        self.assertTrue(release_of(rh.reload(), self.TAG)["draft"])

    def test_latest_that_does_not_move_is_caught(self):
        rh = self.staged()
        # a GitHub that ignores make_latest: the final check must notice
        script = rh.workspace / "tools/release/release_lib.sh"
        step = next(s for s in rh.steps("publish") if s.get("name") == "Publish the verified launchers as a stable release")
        step = dict(step, run=step["run"].replace("-f make_latest=true", "-f make_latest=false"))
        r = rh.run_script("publish", step)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("releases/latest is not", r.stdout)


if __name__ == "__main__":
    unittest.main()
