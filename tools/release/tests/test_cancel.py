"""Cancelling a tool reaches the processes it started (a POSIX session; a Job Object on Windows), and the
Windows-only helpers behave. The process tests run on Linux, on Windows and under Wine."""

import os
from pathlib import Path, PureWindowsPath
import subprocess
import sys
import tempfile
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
