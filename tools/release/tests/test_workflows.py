"""release.yml and promote.yml must agree with the asset set that promote_check.sh defines.

promote_check.sh is the single definition of the set; nothing here opens the network. The checks are textual, on
purpose: they fail when someone writes a count or a file list into a workflow that disagrees with the script."""

from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
CHECK = (ROOT / "tools/release/promote_check.sh").read_text()
RELEASE = (ROOT / ".github/workflows/release.yml").read_text()
PROMOTE = (ROOT / ".github/workflows/promote.yml").read_text()
LAUNCHERS = ["FlatOut2Recomp-Launcher-x86_64.exe", "FlatOut2Recomp-Launcher-x86_64.AppImage"]


def script_set():
    """(fixed files, number of assets including the FFmpeg source archive and SHA256SUMS)"""
    body = re.search(r"^fixed=\(\n(.*?)^\)", CHECK, re.S | re.M).group(1)
    fixed = body.split()
    return fixed, len(fixed) + 2


def release_files():
    body = re.search(r"^\s*files=\(\n(.*?)^\s*\)", RELEASE, re.S | re.M).group(1)
    return [w.strip('"') for w in body.split()]


class Workflows(unittest.TestCase):
    def test_the_script_set_has_twelve_assets(self):
        fixed, count = script_set()
        self.assertEqual(count, 12)
        for f in LAUNCHERS:
            self.assertIn(f, fixed)

    def test_release_publishes_exactly_the_script_set(self):
        fixed, count = script_set()
        names = release_files()
        self.assertEqual(sorted(n for n in names if n != '${ffmpeg_source[0]}'), sorted(fixed))
        self.assertIn("${ffmpeg_source[0]}", names)
        self.assertEqual(len(names) + 1, count)  # plus SHA256SUMS

    def test_publish_needs_and_downloads(self):
        publish = RELEASE[RELEASE.index("\n  publish:"):]
        self.assertRegex(publish, r"needs: \[kit, launcher, win-dry-run, prune\]")
        push_arm = re.search(r"\(github\.event_name == 'push'.*?\)\s*\|\|", publish, re.S).group(0)
        self.assertIn("needs.launcher.result == 'success'", push_arm)
        schedule_arm = publish[publish.index("(github.event_name == 'schedule'"):publish.index("runs-on")]
        self.assertNotIn("launcher", schedule_arm)
        for name in ("kit-linux-x64", "kit-win-x64", "launcher-linux-x64", "launcher-win-x64"):
            self.assertRegex(publish, rf"name: {name}\n")
        self.assertNotIn("pattern: kit-", publish)

    def test_win_dry_run_runs_the_launcher(self):
        job = RELEASE[RELEASE.index("\n  win-dry-run:"):RELEASE.index("\n  prune:")]
        self.assertIn("needs: [kit, launcher]", job)
        self.assertIn("name: launcher-win-x64", job)
        self.assertIn("'--version', '--self-check'", job)

    def test_launcher_job_is_not_on_schedule(self):
        job = RELEASE[RELEASE.index("\n  launcher:"):RELEASE.index("\n  win-dry-run:")]
        self.assertIn("github.event_name != 'schedule'", job)
        self.assertIn("tools/fo2launcher/ci/build.sh", job)
        for name in ("launcher-linux-x64", "launcher-win-x64"):
            self.assertIn(f"artifact: {name}", job)

    def test_launcher_job_builds_and_checks_the_appimage(self):
        job = RELEASE[RELEASE.index("\n  launcher:"):RELEASE.index("\n  win-dry-run:")]
        self.assertIn("tools/release/appimage/build.sh", job)
        for flag in ("--appimage-extract-and-run", "--version", "--self-check", "--licenses"):
            self.assertIn(flag, job)
        self.assertIn("ci/build.sh", job)
        self.assertIn('"$EXE" --version', job)
        self.assertIn('"$EXE" --self-check', job)

    def test_promote_has_no_hard_coded_counts_or_file_lists(self):
        # a number compared with the asset count, or a literal file name of the set, would drift from the script
        self.assertNotRegex(PROMOTE, r"-eq \d{2,}")
        self.assertNotRegex(PROMOTE, r"assets \| length\b.*\d{2,}")
        fixed, _ = script_set()
        for name in fixed:
            self.assertNotIn(name, PROMOTE.replace("FlatOut2Recomp-Launcher-x86_64", ""), name)
        self.assertIn("count=$count", PROMOTE)
        self.assertIn("-eq $COUNT", PROMOTE)

    def test_stable_notes_point_only_to_the_launchers(self):
        notes = re.search(r'notes="Stable release.*?(?=\n\s*gh release create)', PROMOTE, re.S).group(0)
        for f in LAUNCHERS:
            self.assertIn(f, notes)
        self.assertNotIn("fo2-kit", notes)
        self.assertNotIn("ffmpeg", notes)
        self.assertIn("Windows was tested under Wine and in a game-free native dry run, not on a Windows PC.", notes)

    def test_nightly_notes_point_only_to_the_launchers(self):
        notes = re.search(r'notes="Experimental nightly.*?(?=\n\s*gh release create)', RELEASE, re.S).group(0)
        for f in LAUNCHERS:
            self.assertIn(f, notes)
        self.assertNotIn("fo2-kit", notes)
        self.assertIn("GITHUB_SHA", notes)

    def test_script_reports_the_count_promote_reads(self):
        self.assertIn("assets $((${#expected[@]} + 1))", CHECK)
        self.assertIn("assets \\([0-9]", PROMOTE)


if __name__ == "__main__":
    unittest.main()
