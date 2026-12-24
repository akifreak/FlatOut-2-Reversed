"""release.yml and promote.yml must agree with the asset set that promote_check.sh defines.

promote_check.sh is the single definition of the set; nothing here opens the network. The checks are textual, on
purpose: they fail when someone writes a count or a file list into a workflow that disagrees with the script."""

from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
CHECK = (ROOT / "tools/release/promote_check.sh").read_text()
SUMS = (ROOT / "tools/release/sums_check.sh").read_text()
RELEASE = (ROOT / ".github/workflows/release.yml").read_text()
PROMOTE = (ROOT / ".github/workflows/promote.yml").read_text()
LAUNCHERS = ["FlatOut2Recomp-Launcher-x86_64.exe", "FlatOut2Recomp-Launcher-x86_64.AppImage"]


def script_set():
    """(the eight fixed kit files, the two launchers): sums_check.sh is the single definition of the sets."""
    kit = re.search(r"^SUMS_KIT_FIXED=\(\n(.*?)^\)", SUMS, re.S | re.M).group(1).split()
    launchers = re.search(r"^SUMS_LAUNCHERS=\((.*?)\)", SUMS, re.M).group(1).split()
    return kit, launchers


def publish_job():
    return RELEASE[RELEASE.index("\n  publish:"):]


class Workflows(unittest.TestCase):
    def test_the_sets_are_nine_kit_files_and_two_launchers(self):
        kit, launchers = script_set()
        self.assertEqual(len(kit) + 1, 9)   # plus the FFmpeg source archive
        self.assertEqual(launchers, LAUNCHERS)
        for f in LAUNCHERS:
            self.assertNotIn(f, kit)

    def test_publish_creates_exactly_the_two_sets(self):
        job = publish_job()
        # the kit release: the nine kit files and SHA256SUMS, a prerelease that is never latest, a draft first
        self.assertRegex(job, r'gh release create "\$kit_tag" "\$\{kit_files\[@\]\}" SHA256SUMS --target "\$GITHUB_SHA" \\\n\s+--prerelease --latest=false --draft')
        self.assertIn('kit_files=("${SUMS_KIT_FIXED[@]}" "${ffmpeg_source[0]}")', job)
        # the player release: only the launchers, no SHA256SUMS
        self.assertRegex(job, r'gh release create "\$TAG" "\$\{SUMS_LAUNCHERS\[@\]\}" --target "\$GITHUB_SHA" --prerelease --draft')
        # SHA256SUMS has the eleven lines
        self.assertIn('sha256sum "${kit_files[@]}" "${SUMS_LAUNCHERS[@]}" > SHA256SUMS', job)
        self.assertIn('sums_expect_exact SHA256SUMS "${kit_files[@]}" "${SUMS_LAUNCHERS[@]}"', job)

    def test_publication_order_is_kit_then_public_check_then_player(self):
        job = publish_job()
        order = [job.index(m) for m in ("Publish the kit release", "Check the published kit through the public endpoint",
                                        "Publish the player release")]
        self.assertEqual(order, sorted(order))

    def test_publish_and_promote_share_one_concurrency_group(self):
        for text in (publish_job(), PROMOTE):
            self.assertRegex(text, r"group: release-write\n\s+cancel-in-progress: false")

    def test_publish_needs_and_downloads(self):
        publish = RELEASE[RELEASE.index("\n  publish:"):]
        self.assertRegex(publish, r"needs: \[kit, launcher, win-dry-run, prune\]")
        self.assertRegex(publish, r"needs\.prune\.result == 'success'\)\)")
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
        # a number compared with an asset count, or a literal file name of the kit set, would drift from the scripts
        self.assertNotRegex(PROMOTE, r"-eq \d{2,}")
        self.assertNotRegex(PROMOTE, r"assets \| length\b.*\d{2,}")
        kit, _ = script_set()
        for name in kit:
            self.assertNotIn(name, PROMOTE, name)
        self.assertIn("player_count=$player_count", PROMOTE)
        self.assertIn("kit_count=$kit_count", PROMOTE)
        self.assertIn("-eq $PLAYER_COUNT", PROMOTE)
        self.assertIn("$KIT_COUNT", PROMOTE)

    def test_promote_publishes_two_files_and_never_touches_the_kit(self):
        job = PROMOTE[PROMOTE.index("\n  publish:"):]
        self.assertNotRegex(job, r"gh release (delete|edit|upload)")
        self.assertNotRegex(job, r"-X (PATCH|DELETE)[^\n]*kit")
        code = "\n".join(l for l in job.splitlines() if not l.lstrip().startswith("#"))
        self.assertNotIn("sha256sum -c", code)   # the draft has no SHA256SUMS: sums_check.sh checks the subset
        self.assertIn('sums_extract "$sums" "$subset" "${SUMS_LAUNCHERS[@]}"', job)
        self.assertIn("-F draft=false -F prerelease=false -f make_latest=true", job)
        self.assertIn("rl_tag_commit", job)

    def test_stable_notes_say_the_launcher_updates_itself(self):
        job = PROMOTE[PROMOTE.index("\n  publish:"):]
        notes = re.search(r'notes="Stable release.*?(?=\n\s*gh release create)', job, re.S).group(0)
        for f in LAUNCHERS:
            self.assertIn(f, notes)
        self.assertIn("v0.1.0 users: download this launcher once; from now on it updates itself.", notes)
        self.assertIn("Windows was tested under Wine and in a game-free native dry run, not on a Windows PC.", notes)
        self.assertNotIn("fo2-kit-", notes)

    def test_nightly_notes_point_only_to_the_launchers(self):
        notes = re.search(r'notes="Experimental nightly.*?(?=\n\s*gh release create)', RELEASE, re.S).group(0)
        for f in LAUNCHERS:
            self.assertIn(f, notes)
        self.assertNotIn("fo2-kit", notes)
        self.assertIn("GITHUB_SHA", notes)
        self.assertIn("$kit_tag", notes)

    def test_script_reports_the_counts_promote_reads(self):
        self.assertIn("player assets ${#SUMS_LAUNCHERS[@]}, kit assets $((${#kit_files[@]} + 1))", CHECK)
        self.assertIn("player assets \\([0-9]", PROMOTE)
        self.assertIn("kit assets \\([0-9]", PROMOTE)

    def test_every_run_script_parses_as_bash_and_the_yaml_loads(self):
        # a stand-in for actionlint, which is not installed everywhere: the YAML loads and each `run:` body is valid bash
        try:
            import yaml
        except ImportError:
            self.skipTest("PyYAML is missing")
        import subprocess
        for path in sorted((ROOT / ".github/workflows").glob("*.yml")):
            doc = yaml.safe_load(path.read_text())
            for job, body in doc["jobs"].items():
                for step in body.get("steps", []):
                    shell = step.get("shell") or body.get("defaults", {}).get("run", {}).get("shell") \
                        or doc.get("defaults", {}).get("run", {}).get("shell", "bash")
                    if "run" in step and shell == "bash":
                        r = subprocess.run(["bash", "-n"], input=step["run"].replace("${{", "$ {{"), text=True, capture_output=True)
                        self.assertEqual(r.returncode, 0, f"{path.name} {job} {step.get('name')}: {r.stderr}")


if __name__ == "__main__":
    unittest.main()
