"""release.yml must agree with the asset set that sums_check.sh defines, and it must stay a draft-only workflow.

sums_check.sh is the single definition of the set; nothing here opens the network. The checks are textual, on purpose:
they fail when someone writes a count or a file list into a workflow that disagrees with the script, or brings back a
nightly, a schedule, a push-publish or an undraft."""

from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
CHECK = (ROOT / "tools/release/release_check.sh").read_text()
SUMS = (ROOT / "tools/release/sums_check.sh").read_text()
RELEASE = (ROOT / ".github/workflows/release.yml").read_text()
LAUNCHERS = ["FlatOut2Recomp-Launcher-x86_64.exe", "FlatOut2Recomp-Launcher-x86_64.AppImage"]


def script_set():
    """(the eight fixed kit files, the two launchers): sums_check.sh is the single definition of the sets."""
    kit = re.search(r"^SUMS_KIT_FIXED=\(\n(.*?)^\)", SUMS, re.S | re.M).group(1).split()
    launchers = re.search(r"^SUMS_LAUNCHERS=\((.*?)\)", SUMS, re.M).group(1).split()
    return kit, launchers


def draft_job():
    return RELEASE[RELEASE.index("\n  draft:"):]


def code_of(text):
    return "\n".join(l for l in text.splitlines() if not l.lstrip().startswith("#"))


class Workflows(unittest.TestCase):
    def test_the_sets_are_nine_kit_files_and_two_launchers(self):
        kit, launchers = script_set()
        self.assertEqual(len(kit) + 1, 9)   # plus the FFmpeg source archive
        self.assertEqual(launchers, LAUNCHERS)
        for f in LAUNCHERS:
            self.assertNotIn(f, kit)

    def test_no_nightly_no_schedule_no_promotion_anywhere(self):
        self.assertFalse((ROOT / ".github/workflows/promote.yml").exists())
        self.assertFalse((ROOT / "tools/release/promote_check.sh").exists())
        for path in sorted((ROOT / ".github/workflows").glob("*.yml")) + sorted((ROOT / "tools/release").glob("*.sh")):
            code = code_of(path.read_text())
            self.assertNotRegex(code, r"(?i)nightly", path.name)
            self.assertNotRegex(code, r"(?m)^\s*schedule:", path.name)
            self.assertNotIn("cron", code, path.name)
        self.assertNotIn("push-publish", RELEASE)

    def test_triggers_are_push_and_a_dispatch_with_a_version(self):
        head = RELEASE[:RELEASE.index("\npermissions:")]
        self.assertRegex(head, r"push:\n\s+branches: \[main\]")
        self.assertRegex(head, r"workflow_dispatch:\n\s+inputs:\n\s+version:\n(?:.*\n)*?\s+required: true")
        self.assertIn("format('draft v{0}', inputs.version)", head)   # the gate finds the run by this title

    def test_the_draft_job_runs_only_on_a_dispatch_and_is_the_only_writer_besides_preflight(self):
        self.assertRegex(draft_job(), r"if: github\.event_name == 'workflow_dispatch'")
        self.assertRegex(draft_job(), r"needs: \[kit, launcher, win-dry-run\]")
        writers = re.findall(r"^  (\w[\w-]*):\n(?:(?!^  \w).*\n)*?    permissions:\n      contents: write", RELEASE, re.M)
        self.assertEqual(sorted(writers), ["draft", "preflight"])
        self.assertRegex(RELEASE[:RELEASE.index("\njobs:")], r"permissions:\n  contents: read")

    def test_it_never_publishes_never_undrafts_never_deletes_never_marks_latest(self):
        code = code_of(RELEASE)
        self.assertNotRegex(code, r"draft=false")
        self.assertNotIn("make_latest", code)
        self.assertNotRegex(code, r"--latest(?!=false)")
        self.assertNotRegex(code, r"gh release (delete|edit|upload)")
        self.assertNotRegex(code, r"-X (PATCH|DELETE|PUT|POST)")
        self.assertNotRegex(code, r"--cleanup-tag")
        # both creations are drafts
        self.assertEqual(len(re.findall(r"gh release create", code)), 2)
        for create in re.findall(r"gh release create.*?--notes \"\$notes\"", code, re.S):
            self.assertIn("--draft", create)

    def test_the_drafts_hold_exactly_the_two_sets(self):
        job = draft_job()
        self.assertRegex(job, r'gh release create "\$kit_tag" "\$\{kit_files\[@\]\}" SHA256SUMS --target "\$GITHUB_SHA" \\\n\s+--prerelease --latest=false --draft')
        self.assertIn('kit_files=("${SUMS_KIT_FIXED[@]}" "${ffmpeg_source[0]}")', job)
        self.assertRegex(job, r'gh release create "\$tag" "\$\{SUMS_LAUNCHERS\[@\]\}" --target "\$GITHUB_SHA" --latest=false --draft')
        self.assertIn('sha256sum "${kit_files[@]}" "${SUMS_LAUNCHERS[@]}" > SHA256SUMS', job)
        self.assertIn('sums_expect_exact SHA256SUMS "${kit_files[@]}" "${SUMS_LAUNCHERS[@]}"', job)
        self.assertIn("tag=v$VERSION", job)

    def test_kit_draft_before_player_draft_and_refusal_before_both(self):
        job = draft_job()
        order = [job.index(m) for m in ("Refuse again", "Create the kit draft", "Create the player draft", "Stage the drafts")]
        self.assertEqual(order, sorted(order))

    def test_the_version_input_reaches_the_scripts_only_through_the_environment(self):
        self.assertNotRegex(code_of(RELEASE), r"run: .*\$\{\{ *inputs\.version")
        for m in re.finditer(r"run: \|\n((?:\s{10}.*\n)+)", RELEASE):
            self.assertNotIn("${{ inputs", m.group(1))

    def test_the_heavy_jobs_wait_for_the_preflight_and_run_on_push_too(self):
        for job in ("kit", "launcher"):
            text = RELEASE[RELEASE.index(f"\n  {job}:"):]
            text = text[:text.index("\n    runs-on")]
            self.assertIn("needs: [preflight]", text)
            self.assertIn("needs.preflight.result == 'skipped'", text)

    def test_the_draft_job_keeps_the_gate_artifacts_for_14_days(self):
        job = draft_job()
        for name in ("draft-kit", "draft-player"):
            self.assertRegex(job, rf"name: {name}\n\s+retention-days: 14")

    def test_draft_job_downloads(self):
        job = draft_job()
        for name in ("kit-linux-x64", "kit-win-x64", "launcher-linux-x64", "launcher-win-x64"):
            self.assertRegex(job, rf"name: {name}\n")
        self.assertNotIn("pattern: kit-", job)

    def test_win_dry_run_runs_the_launcher(self):
        job = RELEASE[RELEASE.index("\n  win-dry-run:"):RELEASE.index("\n  draft:")]
        self.assertIn("needs: [kit, launcher]", job)
        self.assertIn("name: launcher-win-x64", job)
        self.assertIn("'--version', '--self-check'", job)

    def test_launcher_job_builds_and_checks_the_appimage(self):
        job = RELEASE[RELEASE.index("\n  launcher:"):RELEASE.index("\n  win-dry-run:")]
        self.assertIn("tools/release/appimage/build.sh", job)
        for flag in ("--appimage-extract-and-run", "--version", "--self-check", "--licenses"):
            self.assertIn(flag, job)
        self.assertIn("ci/build.sh", job)
        self.assertIn("tools/fo2launcher/ci/build.sh", job)
        for name in ("launcher-linux-x64", "launcher-win-x64"):
            self.assertIn(f"artifact: {name}", job)
        self.assertIn('"$EXE" --version', job)
        self.assertIn('"$EXE" --self-check', job)

    def test_release_check_reports_the_counts(self):
        self.assertIn("player assets ${#SUMS_LAUNCHERS[@]}, kit assets $((${#kit_files[@]} + 1 + has_sig))", CHECK)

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
