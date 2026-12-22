"""Cancelling a tool reaches the processes it started (a POSIX session; a Job Object on Windows), and the
Windows-only helpers behave. The process tests run on Linux, on Windows and under Wine."""

import io
import os
from pathlib import Path, PureWindowsPath
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock

from tools.release import fo2build

TREE = ("import subprocess, sys, time\n"
        "child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(120)'])\n"
        "print(child.pid, flush=True)\n"
        "time.sleep(120)\n")


def exists(pid):
    """Is the process running (a zombie is not)?"""
    if os.name != "posix":
        return fo2build._alive_windows(pid)
    try:
        return Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] != "Z"
    except OSError:
        return False


def wait_gone(pid, seconds=15):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if not exists(pid):
            return True
        time.sleep(0.1)
    return not exists(pid)


class CancelTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.ctx = fo2build.Context(self.root / "kit", None, None, self.root / "work", 1, fo2build.Progress())
        self.pids = []
        self.addCleanup(self.reap)

    def reap(self):
        for pid in self.pids:
            if exists(pid):
                try:
                    os.kill(pid, 9)
                except OSError:
                    pass

    def test_an_interrupt_stops_the_tool_and_what_it_started(self):
        def interrupt(line):
            self.pids.append(int(line))
            raise KeyboardInterrupt

        with self.assertRaises(KeyboardInterrupt):
            self.ctx.run([sys.executable, "-c", TREE], "tree.log", on_line=interrupt)
        self.assertEqual(len(self.pids), 1)
        self.assertTrue(wait_gone(self.pids[0]), "the grandchild survived the cancellation")
        self.assertEqual(fo2build._JOBS, {})

    def test_stop_tree_directly(self):
        process = subprocess.Popen([sys.executable, "-c", TREE], stdout=subprocess.PIPE,
                                   start_new_session=(os.name == "posix"))
        self.addCleanup(process.stdout.close)
        fo2build.track_tree(process)
        child = int(process.stdout.readline())
        self.pids.append(child)
        self.assertTrue(exists(child))
        fo2build.stop_tree(process, fo2build.signal.SIGTERM)
        process.wait(timeout=15)
        fo2build.release_tree(process)
        self.assertTrue(wait_gone(child))

    def test_alive_does_not_hurt_the_process_it_asks_about(self):
        process = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
        self.addCleanup(process.wait)
        self.addCleanup(process.kill)
        self.assertTrue(fo2build.alive(process.pid))
        time.sleep(0.3)
        self.assertIsNone(process.poll(), "alive() ended the process")
        self.assertTrue(fo2build.alive(os.getpid()))
        process.kill()
        process.wait()
        self.assertFalse(fo2build.alive(process.pid))


SILENT = ("import subprocess, sys, time\n"
          "child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(120)'])\n"
          "sys.stdout.write('started %d\\n' % child.pid); sys.stdout.flush()\n"
          "time.sleep(120)\n")
PARTIAL = ("import sys, time\n"
           "sys.stdout.write('half a li'); sys.stdout.flush()\n"
           "time.sleep(120)\n")


class StopFileTests(unittest.TestCase):
    """--stop-file: the launcher's cancel. The builder never deletes the file."""

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.stop = self.root / "stop-1"
        self.ctx = fo2build.Context(self.root / "kit", None, None, self.root / "work", 1, fo2build.Progress(io.StringIO()),
                                    self.stop)
        self.pids = []
        self.addCleanup(self.reap)

    def reap(self):
        for pid in self.pids:
            if exists(pid):
                try:
                    os.kill(pid, 9)
                except OSError:
                    pass

    def stop_later(self, seconds=0.6):
        timer = threading.Timer(seconds, self.stop.touch)
        timer.start()
        self.addCleanup(timer.cancel)

    def test_a_stop_file_at_the_start_stops_at_once_with_130_and_touches_nothing(self):
        self.stop.touch()
        stream = io.StringIO()
        work = self.root / "work"
        status = fo2build.main(["--game", str(self.root / "game"), "--out", str(self.root / "out"), "--work", str(work),
                                "--stop-file", str(self.stop)], fo2build.Progress(stream))
        self.assertEqual(status, 130)
        self.assertIn("[fo2build] failed - interrupted; run again to resume", stream.getvalue())
        self.assertNotIn("validate", stream.getvalue())
        self.assertFalse(work.exists())
        self.assertTrue(self.stop.exists(), "the builder deleted the stop file")

    def test_a_silent_tool_is_stopped_with_what_it_started(self):
        output = []
        self.stop_later()
        started = time.monotonic()
        with self.assertRaises(fo2build.Stopped):
            self.ctx.run([sys.executable, "-c", SILENT], "silent.log", on_line=output.append)
        self.assertLess(time.monotonic() - started, 20)
        pid = int(output[0].split()[1])
        self.pids.append(pid)
        self.assertTrue(wait_gone(pid), "the grandchild survived the stop")
        self.assertTrue(self.stop.exists())
        self.assertEqual(fo2build._JOBS, {})

    def test_a_tool_with_a_partial_line_and_no_more_output_is_stopped(self):
        output = []
        self.stop_later()
        with self.assertRaises(fo2build.Stopped):
            self.ctx.run([sys.executable, "-c", PARTIAL], "partial.log", on_line=output.append)
        self.assertEqual(output, [])

    def test_a_partial_last_line_is_delivered_when_the_tool_ends(self):
        output = []
        self.ctx.run([sys.executable, "-c", "import sys; sys.stdout.write('one\\ntwo')"], "p.log", on_line=output.append)
        self.assertEqual(output, ["one", "two"])

    def test_a_surviving_grandchild_does_not_hold_up_a_finished_tool(self):
        code = ("import subprocess, sys\n"
                "c = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(120)'])\n"
                "print(c.pid, flush=True)\n")
        output = []
        started = time.monotonic()
        self.ctx.run([sys.executable, "-c", code], "gc.log", on_line=output.append)
        self.assertLess(time.monotonic() - started, 30)
        pid = int(output[0])
        self.pids.append(pid)
        self.assertTrue(wait_gone(pid))

    def test_no_stop_file_means_no_stop(self):
        self.assertEqual(self.ctx.run([sys.executable, "-c", "print('ok')"], "ok.log", capture=True), "ok")

    def test_stop_during_validation_is_checked_between_archives(self):
        game = self.root / "game"
        game.mkdir()
        (game / "FlatOut2.exe").write_bytes(b"exe")
        (game / "d3dx9_30.dll").write_bytes(b"dll")
        (game / "filesystem").write_text("a.bfs b.bfs")
        for name in ("a.bfs", "b.bfs"):
            (game / name).write_bytes(b"x")
        tool = self.root / "bfstool"
        tool.write_bytes(b"x")
        opened = []

        def archive_names(archive):
            opened.append(archive.name)
            self.stop.touch()
            return []

        module = mock.Mock(archive_names=archive_names, SCRIPTS=[], LANGUAGE=mock.Mock())
        with mock.patch.object(fo2build, "importlib_load", return_value=module), \
                mock.patch.object(fo2build, "EXE_MD5", fo2build.md5_of(game / "FlatOut2.exe")):
            with self.assertRaises(fo2build.Stopped):
                fo2build.check_game(game, tool, tool, stop=self.ctx.check_stop)
        self.assertEqual(opened, ["a.bfs"])
        self.assertEqual(sorted(p.name for p in game.iterdir()), ["FlatOut2.exe", "a.bfs", "b.bfs", "d3dx9_30.dll", "filesystem"])

    def test_stop_during_validation_in_a_run_exits_130_before_the_lift(self):
        kit = self.root / "kit"
        kit.mkdir()
        (kit / "manifest.json").write_text('{"platform": "linux-x64"}')
        game = self.root / "game"
        game.mkdir()

        def validating(*args, stop=None, **kwargs):
            self.stop.touch()           # the launcher's cancel arrives while the game folder is checked
            stop()
            return {}

        stream = io.StringIO()
        with mock.patch.object(fo2build, "KIT", kit), mock.patch.object(fo2build, "check_game", validating), \
                mock.patch.object(fo2build, "run_lift") as lift:
            status = fo2build.main(["--game", str(game), "--out", str(self.root / "out"), "--work", str(self.root / "w"),
                                    "--stop-file", str(self.stop)], fo2build.Progress(stream))
        self.assertEqual(status, 130)
        lift.assert_not_called()

    def test_the_archive_and_install_stages_check_between_steps(self):
        self.stop.touch()
        with mock.patch.object(fo2build, "archive_key", return_value="k"), self.assertRaises(fo2build.Stopped):
            fo2build.run_archive(self.ctx, {"archives": []})
        self.assertFalse((self.root / "work/logs").exists())


class WindowsBranchTests(unittest.TestCase):
    """What can be checked without Windows: the choice of mechanism and the path spelling."""

    def test_cmake_path_uses_forward_slashes_on_windows_only(self):
        with mock.patch.object(fo2build.sys, "platform", "win32"):
            self.assertEqual(fo2build.cmake_path("C:\\Users\\a b\\kit\\ninja.exe"), "C:/Users/a b/kit/ninja.exe")
        with mock.patch.object(fo2build.sys, "platform", "linux"):
            self.assertEqual(fo2build.cmake_path("/home/a b/kit"), "/home/a b/kit")

    def test_stop_tree_on_windows_ends_the_job_then_falls_back_to_taskkill(self):
        process = mock.Mock(pid=4242)
        job = mock.Mock()
        job.terminate.return_value = True
        with mock.patch.object(fo2build.os, "name", "nt"), mock.patch.dict(fo2build._JOBS, {4242: job}), \
                mock.patch.object(fo2build.subprocess, "run") as run:
            fo2build.stop_tree(process, 15)
            job.terminate.assert_called_once()
            run.assert_not_called()
            job.terminate.return_value = False
            fo2build.stop_tree(process, 15)
            self.assertEqual(run.call_args[0][0], ["taskkill", "/T", "/F", "/PID", "4242"])
            process.terminate.assert_called_once()

    def test_stop_tree_on_windows_without_a_job_uses_taskkill(self):
        process = mock.Mock(pid=7)
        with mock.patch.object(fo2build.os, "name", "nt"), mock.patch.object(fo2build.subprocess, "run") as run:
            fo2build.stop_tree(process, 9)
        self.assertEqual(run.call_args[0][0], ["taskkill", "/T", "/F", "/PID", "7"])

    def test_alive_on_windows_never_uses_os_kill(self):
        with mock.patch.object(fo2build.os, "name", "nt"), \
                mock.patch.object(fo2build, "_alive_windows", return_value=True) as ask, \
                mock.patch.object(fo2build.os, "kill") as kill:
            self.assertTrue(fo2build.alive(99))
        ask.assert_called_once_with(99)
        kill.assert_not_called()

    def test_guest_and_host_options_carry_no_backslashes_on_windows(self):
        win = PureWindowsPath
        ctx = mock.Mock(windows=True, build=win("C:/b"), ninja=win("C:/n/ninja.exe"))
        with mock.patch.object(fo2build.sys, "platform", "win32"):
            flags = fo2build.guest_flags(ctx, win("C:/w"), win("C:/i"), win("C:/p"), win("C:/g"), win("C:/b"))
            options = fo2build.host_options(ctx, (win("C:/cc.exe"), win("C:/cxx.exe")), win("C:/d"), True)
        self.assertFalse([f for f in flags + options if "\\" in f])
        self.assertIn("-DFO2_SDL_DIR=C:/d/sdl3", options)
        self.assertNotIn("-DCMAKE_SYSTEM_NAME=Windows", options)   # only when cross-building from another host


if __name__ == "__main__":
    unittest.main()
