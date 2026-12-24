"""A rehearsal harness for the release workflows: it takes the `run:` scripts of a job's steps out of the workflow YAML and
runs them, in order, with the real bash (`bash -eo pipefail`, as GitHub runs `shell: bash`), synthetic artifacts, and a
fake `gh` (fake_gh.py) on PATH. `if:` conditions are evaluated, `uses:` steps are skipped, step outputs flow on."""

import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile

try:
    import yaml
except ImportError:   # the tests skip themselves (need_tools in test_release_check)
    yaml = None

ROOT = Path(__file__).resolve().parents[3]
FAKE_GH = Path(__file__).resolve().parent / "fake_gh.py"
TOKEN = re.compile(r"'[^']*'|[A-Za-z_][\w-]*(?:\.[\w-]+)+(?:\(\))?|&&|\|\||==|!=|!|\(|\)|\s+|[\w]+")
EXPR = re.compile(r"\$\{\{\s*(.+?)\s*\}\}")


def load_workflow(name):
    with open(ROOT / ".github/workflows" / name) as f:
        return yaml.safe_load(f)


class Rehearsal:
    def __init__(self, test, workflow, repo="owner/repo", sha="ab" * 20, event="push", ref_name="main", version="0.2.0",
                 ref="refs/heads/main"):
        base = Path("/tmp/opencode") if Path("/tmp/opencode").is_dir() else Path(tempfile.gettempdir())
        self.dir = Path(tempfile.mkdtemp(prefix="rehearsal.", dir=base))
        test.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.workflow = load_workflow(workflow)
        self.sha, self.repo, self.event, self.ref_name = sha, repo, event, ref_name
        self.version, self.ref = version, ref
        self.outputs = {}           # {"step id": {"name": value}} and {"job:<needs>": {...}}
        self.needs = {}
        self.log = self.dir / "gh.log"
        self.state_file = self.dir / "state.json"
        self.log.write_text("")
        self.state = {"releases": [], "tags": {}, "tag_objects": {}, "next_id": 1000, "clock": 0, "latest": None,
                      "fail": [], "corrupt": [], "runs": [], "jobs": {}, "heads": {"main": sha}}
        self.save()
        self.bin = self.dir / "bin"
        self.bin.mkdir()
        shim = self.bin / "gh"
        shim.write_text(f'#!/bin/sh\nexec "{sys.executable}" "{FAKE_GH}" "$@"\n')
        shim.chmod(shim.stat().st_mode | stat.S_IXUSR)
        git = self.bin / "git"   # the checkout is not rehearsed: fetch is a no-op, HEAD is the run's commit
        git.write_text('#!/bin/sh\ncase "$1" in\n  merge-base) [ -e "$FAKE_NOT_ON_MAIN" ] && exit 1; exit 0;;\n'
                       '  rev-parse) echo "$GITHUB_SHA";;\n  *) exit 0;;\nesac\n')
        git.chmod(git.stat().st_mode | stat.S_IXUSR)
        self.workspace = self.dir / "work"
        self.temp = self.dir / "temp"
        self.workspace.mkdir()
        self.temp.mkdir()
        # the workspace: the repository's release tools (the heavy kit check replaced by a stub), and the docs file
        rel = self.workspace / "tools/release"
        rel.mkdir(parents=True)
        for entry in (ROOT / "tools/release").iterdir():
            if entry.name in ("tests", "__pycache__", "check_kit.py"):
                continue
            os.symlink(entry, rel / entry.name)
        (rel / "check_kit.py").write_text("import sys\nprint('check_kit stub', sys.argv[1:])\n")
        (self.workspace / "docs").mkdir()
        shutil.copy(ROOT / "docs/release.md", self.workspace / "docs/release.md")
        self.github_output = self.dir / "github_output"
        self.github_output.write_text("")

    # state of the fake GitHub
    def save(self):
        self.state_file.write_text(json.dumps(self.state))

    def reload(self):
        self.state = json.loads(self.state_file.read_text())
        return self.state

    def add_release(self, tag, *, draft=False, prerelease=True, target=None, published_at="2026-12-01T00:00:00Z",
                    assets=(), tag_commit=None):
        self.reload()
        self.state["next_id"] += 1
        rel = {"id": self.state["next_id"], "tag_name": tag, "draft": draft, "prerelease": prerelease,
               "target_commitish": target or self.sha, "published_at": None if draft else published_at, "assets": []}
        import base64
        for name, data in assets:
            self.state["next_id"] += 1
            rel["assets"].append({"id": self.state["next_id"], "name": name, "data": base64.b64encode(data).decode()})
        self.state["releases"].append(rel)
        if tag_commit is not None:
            self.state["tags"][tag] = {"type": "commit", "sha": tag_commit}
        self.save()
        return rel

    def add_tag(self, name, commit, annotated_as=None, message=""):
        self.reload()
        if annotated_as:
            self.state["tags"][name] = {"type": "tag", "sha": annotated_as}
            self.state["tag_objects"][annotated_as] = {"object": {"type": "commit", "sha": commit}, "message": message}
        else:
            self.state["tags"][name] = {"type": "commit", "sha": commit}
        self.save()

    def set_fail(self, *needles):
        self.reload()
        self.state["fail"] = list(needles)
        self.save()

    def calls(self):
        return self.log.read_text().splitlines()

    # evaluating expressions
    def lookup(self, path):
        parts = path.split(".")
        if parts[0] == "steps":
            return self.outputs.get(parts[1], {}).get(parts[3], "")
        if parts[0] == "needs":
            return self.needs.get(parts[1], {}).get(parts[3] if len(parts) > 3 else "result", "")
        return {"github.event_name": self.event, "github.token": "token", "github.repository": self.repo,
                "github.ref_name": self.ref_name, "github.ref": self.ref, "inputs.version": self.version, "runner.temp": str(self.temp),
                "github.sha": self.sha}.get(path, "")

    def evaluate(self, expr):
        out = []
        for m in TOKEN.finditer(expr):
            t = m.group(0)
            if t.startswith("'") or t.isspace() or t in ("==", "!=", "(", ")") or re.fullmatch(r"\w+", t):
                out.append(t)
            elif t == "&&":
                out.append(" and ")
            elif t == "||":
                out.append(" or ")
            elif t == "!":
                out.append(" not ")
            else:
                out.append(f"V({t!r})")
        return eval("".join(out), {"V": self.lookup})

    def expand(self, text):
        return EXPR.sub(lambda m: str(self.evaluate(m.group(1))), text)

    # running
    def base_env(self):
        env = {k: os.environ[k] for k in ("HOME", "LANG", "LC_ALL", "TZ") if k in os.environ}
        env.update({
            "PATH": f"{self.bin}:" + os.environ["PATH"], "GH_TOKEN": "token", "GH_REPO": self.repo,
            "GITHUB_REPOSITORY": self.repo, "GITHUB_SHA": self.sha, "GITHUB_REF_NAME": self.ref_name, "GITHUB_REF": self.ref,
            "GITHUB_EVENT_NAME": self.event, "GITHUB_OUTPUT": str(self.github_output), "RUNNER_TEMP": str(self.temp),
            "GITHUB_WORKSPACE": str(self.workspace), "FAKE_GH_STATE": str(self.state_file), "FAKE_GH_LOG": str(self.log),
            "FAKE_NOT_ON_MAIN": str(self.dir / "not_on_main"),
        })
        return env

    def steps(self, job):
        return self.workflow["jobs"][job]["steps"]

    def run_script(self, job, step, extra_env=None):
        env = self.base_env()
        for k, v in (self.workflow["jobs"][job].get("env") or {}).items():
            env[k] = self.expand(str(v))
        for k, v in (step.get("env") or {}).items():
            env[k] = self.expand(str(v))
        env.update(extra_env or {})
        workdir = self.workspace / (step.get("working-directory") or ".")
        script = self.dir / "step.sh"
        script.write_text(step["run"])
        self.github_output.write_text("")
        r = subprocess.run(["bash", "--noprofile", "--norc", "-eo", "pipefail", str(script)], cwd=workdir, env=env,
                           capture_output=True, text=True)
        out = {}
        for line in self.github_output.read_text().splitlines():
            k, _, v = line.partition("=")
            out[k] = v
        if step.get("id"):
            self.outputs[step["id"]] = out
        return r

    def run_job(self, job, extra_env=None, stop_after=None):
        """Run every step whose `if` holds. Returns [(step name, "skipped"|CompletedProcess)]; stops at the first failure."""
        results = []
        for step in self.steps(job):
            name = step.get("name") or step.get("uses")
            if "run" not in step or ("if" in step and not self.evaluate(str(step["if"]).strip())):
                results.append((name, "skipped"))
                continue
            r = self.run_script(job, step, extra_env)
            results.append((name, r))
            if r.returncode != 0 or name == stop_after:
                break
        return results

    def failed(self, results):
        return next(((n, r) for n, r in results if r != "skipped" and r.returncode != 0), None)
