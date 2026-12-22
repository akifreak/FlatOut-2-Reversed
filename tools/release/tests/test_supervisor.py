"""Linux: a tool dies with the builder (a supervisor process holds a pipe to the builder; EOF ends the tool)."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import textwrap
import time
import unittest

from tools.release import fo2build

REPO = Path(__file__).resolve().parents[3]

HARNESS = textwrap.dedent("""
    import io, os, sys
    from pathlib import Path
    sys.path.insert(0, {repo!r})
    from tools.release import fo2build
    mode, work, marker = sys.argv[1:4]
    work = Path(work)
    ctx = fo2build.Context(work / "kit", None, None, work / "work", 1, fo2build.Progress(io.StringIO()))
    if mode == "start":
        fo2build.track_tree = lambda process: os.kill(os.getpid(), 9)   # killed right after the tool was started
    tool = ("import os, subprocess, sys, time\\n"
            "# " + marker + "\\n"
            "if {grandchild!r}:\\n"
            "    subprocess.Popen([sys.executable, '-c', '# ' + {marker!r} + chr(10) + 'import time; time.sleep(300)'])\\n"
            "open(sys.argv[1], 'w').write('up')\\n"
            "time.sleep(300)\\n")
    ctx.run([sys.executable, "-c", tool, str(work / "up")], "t.log")
""")


def marked(marker):
    """Live processes (not zombies) whose command line carries the marker."""
    found = []
    for entry in Path("/proc").iterdir():
        if not entry.name.isdigit() or int(entry.name) == os.getpid():
            continue
        try:
            command = (entry / "cmdline").read_bytes()
            state = (entry / "stat").read_text().rsplit(")", 1)[1].split()[0]
        except OSError:
            continue
        if marker.encode() in command and state != "Z" and b"unittest" not in command:
            found.append(int(entry.name))
    return found


@unittest.skipUnless(sys.platform.startswith("linux"), "the supervisor is Linux only")
class SupervisorTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.marker = f"FO2SUPERVISOR{os.getpid()}X{time.monotonic_ns()}"
        self.addCleanup(self.reap)

    def reap(self):
        for pid in marked(self.marker):
            try:
                os.kill(pid, 9)
            except OSError:
                pass

    def start(self, mode, grandchild=False):
        code = HARNESS.format(repo=str(REPO), grandchild=grandchild, marker=self.marker)
        return subprocess.Popen([sys.executable, "-I", "-c", code,
                                 mode, str(self.root), self.marker], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)

    def wait_up(self, builder):
        end = time.monotonic() + 30
        while time.monotonic() < end and not (self.root / "up").exists():
            if builder.poll() is not None:
                self.fail(f"the builder ended early: {builder.stderr.read().decode()}")
            time.sleep(0.1)
        self.assertTrue((self.root / "up").exists())

    def wait_gone(self, seconds=20):
        end = time.monotonic() + seconds
        while time.monotonic() < end and marked(self.marker):
            time.sleep(0.1)
        self.assertEqual(marked(self.marker), [], "a tool survived the builder")

    def test_a_silent_tool_dies_with_the_builder(self):
        builder = self.start("silent")
        self.addCleanup(builder.stderr.close)
        self.wait_up(builder)
        self.assertTrue(marked(self.marker))
        builder.kill()
        builder.wait()
        self.wait_gone()

    def test_a_grandchild_dies_with_the_builder_too(self):
        builder = self.start("silent", grandchild=True)
        self.addCleanup(builder.stderr.close)
        self.wait_up(builder)
        self.assertGreaterEqual(len(marked(self.marker)), 2)
        builder.kill()
        builder.wait()
        self.wait_gone()

    def test_a_builder_killed_while_the_tool_starts_leaves_nothing(self):
        builder = self.start("start")
        self.addCleanup(builder.stderr.close)
        self.assertEqual(builder.wait(timeout=30), -9)
        self.wait_gone()

    def test_the_exit_code_and_output_pass_through(self):
        ctx = fo2build.Context(self.root / "kit", None, None, self.root / "work", 1, fo2build.Progress())
        self.assertEqual(ctx.run([sys.executable, "-c", "print('hello')"], "a.log", capture=True), "hello")
        with self.assertRaisesRegex(fo2build.BuildError, r"exit code 3"):
            ctx.run([sys.executable, "-c", "import sys; sys.exit(3)"], "b.log")
        with self.assertRaisesRegex(fo2build.BuildError, "cannot start|exit code 127"):
            ctx.run([str(self.root / "no-such-tool")], "c.log")

    def test_a_stop_still_ends_the_supervised_tool(self):
        stop = self.root / "stop"
        ctx = fo2build.Context(self.root / "kit", None, None, self.root / "work", 1, fo2build.Progress(), stop)
        stop.touch()
        with self.assertRaises(fo2build.Stopped):
            ctx.run([sys.executable, "-c", f"# {self.marker}\nimport time; time.sleep(300)"], "s.log")
        self.assertEqual(marked(self.marker), [])


if __name__ == "__main__":
    unittest.main()
