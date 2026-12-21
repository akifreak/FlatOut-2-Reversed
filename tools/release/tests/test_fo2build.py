"""Game-free tests of tools/release/fo2build.py: no game, no kit dependencies, no compiler."""

import hashlib
import io
import json
from pathlib import Path
import re
import tempfile
import unittest
from unittest import mock

from tools.release import fo2build


def make_game(root, exe=b"not the real exe", archives=("data.bfs",), listing=None, dll=True):
    """A fake game folder. The exe's MD5 is patched to the wanted one in the tests that need a match."""
    root = Path(root)
    (root / "FlatOut2.exe").write_bytes(exe)
    if dll:
        (root / "d3dx9_30.dll").write_bytes(b"dll")
    for name in archives:
        (root / name).write_bytes(b"archive")
    if listing is not None:
        (root / "filesystem").write_text("\n".join(listing))
    return root


class CheckGameTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.game = self.root / "game"
        self.game.mkdir()
        patcher = mock.patch.object(fo2build, "EXE_MD5", hashlib.md5(b"the right exe").hexdigest())
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_complete_install_passes(self):
        make_game(self.game, exe=b"the right exe", listing=["data.bfs"])
        info = fo2build.check_game(self.game)
        self.assertEqual([a.name for a in info["archives"]], ["data.bfs"])

    def test_wrong_exe_version_is_rejected_with_a_clear_message(self):
        make_game(self.game, exe=b"the GOG exe", listing=["data.bfs"])
        with self.assertRaises(fo2build.BuildError) as error:
            fo2build.check_game(self.game)
        text = str(error.exception)
        self.assertIn("Wrong version", text)
        self.assertIn(hashlib.md5(b"the GOG exe").hexdigest(), text)
        self.assertIn(fo2build.EXE_MD5, text)

    def test_missing_exe_and_dll(self):
        with self.assertRaises(fo2build.BuildError) as error:
            fo2build.check_game(self.game)
        self.assertIn("FlatOut2.exe is missing", str(error.exception))
        self.assertIn("d3dx9_30.dll is missing", str(error.exception))

    def test_missing_dll_is_an_error(self):
        make_game(self.game, exe=b"the right exe", listing=["data.bfs"], dll=False)
        with self.assertRaisesRegex(fo2build.BuildError, "d3dx9_30.dll is missing"):
            fo2build.check_game(self.game)

    def test_no_archives_is_an_error_not_the_icons_only_fallback(self):
        make_game(self.game, exe=b"the right exe", archives=())
        with self.assertRaisesRegex(fo2build.BuildError, "incomplete"):
            fo2build.check_game(self.game)

    def test_listed_archive_missing(self):
        make_game(self.game, exe=b"the right exe", listing=["data.bfs", "langpack.bfs"])
        with self.assertRaisesRegex(fo2build.BuildError, "langpack.bfs, which is missing"):
            fo2build.check_game(self.game)

    def test_patch_list_is_checked_too(self):
        make_game(self.game, exe=b"the right exe", listing=["data.bfs"])
        (self.game / "patch").write_text("patch.bfs")
        with self.assertRaisesRegex(fo2build.BuildError, "patch.bfs"):
            fo2build.check_game(self.game)
        (self.game / "patch.bfs").write_bytes(b"x")
        names = [a.name for a in fo2build.check_game(self.game)["archives"]]
        self.assertEqual(names, ["data.bfs", "patch.bfs"])

    def test_empty_archive_list(self):
        make_game(self.game, exe=b"the right exe", listing=[])
        with self.assertRaisesRegex(fo2build.BuildError, "lists no archive"):
            fo2build.check_game(self.game)

    def test_game_folder_missing(self):
        with self.assertRaisesRegex(fo2build.BuildError, "does not exist"):
            fo2build.check_game(self.root / "nowhere")

    def test_output_inside_the_game_folder_is_refused(self):
        with self.assertRaisesRegex(fo2build.BuildError, "overlap"):
            fo2build.check_paths(self.game, self.game / "out", self.root / "work")
        with self.assertRaisesRegex(fo2build.BuildError, "overlap"):
            fo2build.check_paths(self.game, self.root / "out", self.game / "work")
        fo2build.check_paths(self.game, self.root / "out", self.root / "work")

    def test_check_game_never_writes_into_the_game_folder(self):
        make_game(self.game, exe=b"the right exe", listing=["data.bfs"])
        before = sorted((p.name, p.stat().st_mtime_ns) for p in self.game.iterdir())
        fo2build.check_game(self.game)
        self.assertEqual(before, sorted((p.name, p.stat().st_mtime_ns) for p in self.game.iterdir()))


class KeyTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def kit(self):
        """A tiny stand-in kit with every input the lift key reads."""
        kit = self.root / "kit"
        files = {
            "external/pcrecomp/tools/lift/lift32.py": "lifter",
            "external/flatout2-portmaster/scripts/run_lift.py": "run",
            "external/flatout2-portmaster/config/hooks.txt": "hooks",
            "tools/recomp/lift_patches.py": "patches",
            "tools/recomp/lift-patches.txt": "data",
        }
        for name, text in files.items():
            path = kit / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        game = self.root / "game"
        game.mkdir(exist_ok=True)
        (game / "FlatOut2.exe").write_bytes(b"exe")
        (game / "d3dx9_30.dll").write_bytes(b"dll")
        return kit, {"exe": game / "FlatOut2.exe", "dll": game / "d3dx9_30.dll"}

    def key(self, kit, game_files):
        ctx = fo2build.Context(kit, self.root / "game", self.root / "out", self.root / "work", 1, fo2build.Progress())
        with mock.patch.object(fo2build, "package_version", lambda name: "1.0"):
            return fo2build.lift_key(ctx, game_files)

    def test_key_is_stable(self):
        kit, game = self.kit()
        self.assertEqual(self.key(kit, game), self.key(kit, game))

    def test_key_changes_with_each_input(self):
        kit, game = self.kit()
        base = self.key(kit, game)
        seen = {base}
        for name in ("external/pcrecomp/tools/lift/lift32.py", "external/flatout2-portmaster/scripts/run_lift.py",
                     "external/flatout2-portmaster/config/hooks.txt", "tools/recomp/lift_patches.py",
                     "tools/recomp/lift-patches.txt"):
            path = kit / name
            original = path.read_text()
            path.write_text(original + " changed")
            changed = self.key(kit, game)
            self.assertNotIn(changed, seen, name)
            seen.add(changed)
            path.write_text(original)
            self.assertEqual(self.key(kit, game), base, name)
        for label in ("exe", "dll"):
            original = game[label].read_bytes()
            game[label].write_bytes(original + b"!")
            self.assertNotEqual(self.key(kit, game), base, label)
            game[label].write_bytes(original)

    def test_key_changes_with_decoder_versions_and_new_files(self):
        kit, game = self.kit()
        base = self.key(kit, game)
        with ((mock.patch.object(fo2build, "package_version", lambda name: "2.0"))):
            ctx = fo2build.Context(kit, self.root / "game", self.root / "out", self.root / "work", 1,
                                   fo2build.Progress())
            self.assertNotEqual(fo2build.lift_key(ctx, game), base)
        (kit / "external/flatout2-portmaster/config/extra.txt").write_text("new")
        self.assertNotEqual(self.key(kit, game), base)

    def test_names_and_contents_cannot_be_confused(self):
        a, b = fo2build.Key("x"), fo2build.Key("x")
        a.add_text("ab", "c")
        b.add_text("a", "bc")
        self.assertNotEqual(a.hexdigest(), b.hexdigest())

    def test_renamed_file_changes_a_tree_key(self):
        tree = self.root / "tree"
        tree.mkdir()
        (tree / "one").write_text("same")
        a = fo2build.Key("t")
        a.add_tree("t", tree)
        (tree / "one").rename(tree / "two")
        b = fo2build.Key("t")
        b.add_tree("t", tree)
        self.assertNotEqual(a.hexdigest(), b.hexdigest())


class AtomicTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def test_completion_record_needs_the_same_key(self):
        state = fo2build.State(self.root / "state")
        self.assertFalse(state.is_done("lift", "k"))
        state.complete("lift", "k")
        self.assertTrue(state.is_done("lift", "k"))
        self.assertFalse(state.is_done("lift", "other"))
        state.invalidate("lift")
        self.assertFalse(state.is_done("lift", "k"))

    def test_torn_or_partial_record_is_not_done(self):
        state = fo2build.State(self.root / "state")
        state.directory.mkdir()
        state.path("lift").write_text('{"key": "k"')
        self.assertFalse(state.is_done("lift", "k"))

    def test_write_leaves_no_temporary_and_replaces_whole(self):
        target = self.root / "file"
        fo2build.write_atomic(target, "old")
        fo2build.write_atomic(target, "new")
        self.assertEqual(target.read_text(), "new")
        self.assertEqual([p.name for p in self.root.iterdir()], ["file"])

    def test_failed_write_keeps_the_old_file(self):
        target = self.root / "file"
        fo2build.write_atomic(target, "old")
        with mock.patch.object(fo2build.os, "replace", side_effect=OSError("disk")):
            with self.assertRaises(OSError):
                fo2build.write_atomic(target, "new")
        self.assertEqual(target.read_text(), "old")

    def test_interrupted_step_is_not_done_and_resumes(self):
        names = ("one", "two", "three")
        steps = fo2build.Steps(self.root / "steps", "key", names)
        self.assertTrue(steps.fresh)
        steps.begin("one")
        steps.finish("one")
        steps.begin("two")      # interrupted here: no marker for "two"
        again = fo2build.Steps(self.root / "steps", "key", names)
        self.assertFalse(again.fresh)
        self.assertTrue(again.done("one"))
        self.assertFalse(again.done("two"))

    def test_rerunning_a_step_invalidates_the_later_ones(self):
        names = ("one", "two", "three")
        steps = fo2build.Steps(self.root / "steps", "key", names)
        for name in names:
            steps.finish(name)
        steps.begin("two")
        self.assertTrue(steps.done("one"))
        self.assertFalse(steps.done("two"))
        self.assertFalse(steps.done("three"))

    def test_other_key_starts_again(self):
        names = ("one", "two")
        steps = fo2build.Steps(self.root / "steps", "key", names)
        steps.finish("one")
        other = fo2build.Steps(self.root / "steps", "other key", names)
        self.assertTrue(other.fresh)
        self.assertFalse(other.done("one"))

    def test_sync_tree_keeps_times_of_unchanged_files(self):
        source, destination = self.root / "s", self.root / "d"
        (source / "sub").mkdir(parents=True)
        (source / "a.txt").write_text("a")
        (source / "sub/b.txt").write_text("b")
        fo2build.sync_tree(source, destination)
        before = (destination / "a.txt").stat().st_mtime_ns
        (source / "sub/b.txt").write_text("changed")
        (destination / "stale.txt").write_text("x")
        fo2build.sync_tree(source, destination)
        self.assertEqual((destination / "a.txt").stat().st_mtime_ns, before)
        self.assertEqual((destination / "sub/b.txt").read_text(), "changed")
        self.assertFalse((destination / "stale.txt").exists())


class OutputTests(unittest.TestCase):
    def test_dry_run_lists_every_stage_without_a_game(self):
        stream = io.StringIO()
        status = fo2build.run(["--dry-run"], fo2build.Progress(stream))
        self.assertEqual(status, 0)
        text = stream.getvalue()
        for stage in fo2build.STAGES:
            self.assertRegex(text, rf"\[fo2build\] {stage} - reads: ")
            self.assertRegex(text, rf"\[fo2build\] {stage} - writes: ")
        self.assertIn("never written", text)

    def test_every_line_has_the_machine_readable_format(self):
        stream = io.StringIO()
        progress = fo2build.Progress(stream)
        fo2build.run(["--dry-run"], progress)
        progress.emit("lift", 42, "multi\nline   message")
        progress.emit("lift", None, "no percent")
        progress.emit("compile", 250, "clamped")
        for line in stream.getvalue().splitlines():
            self.assertRegex(line, fo2build.Progress.LINE.pattern)
        self.assertIn("[fo2build] lift 42 multi line message", stream.getvalue())
        self.assertIn("[fo2build] lift - no percent", stream.getvalue())
        self.assertIn("[fo2build] compile 100 clamped", stream.getvalue())

    def test_ninja_lines_become_percentages(self):
        stream = io.StringIO()
        reporter = fo2build.NinjaProgress(fo2build.Progress(stream), "compile", 10, 90, "objects")
        for line in ("[1/4] CC a.o", "warning: noise", "[2/4] CC b.o", "[4/4] LINK x"):
            reporter(line)
        lines = stream.getvalue().splitlines()
        self.assertEqual(lines, ["[fo2build] compile 30 objects 1/4", "[fo2build] compile 50 objects 2/4",
                                 "[fo2build] compile 90 objects 4/4"])

    def test_failure_is_one_progress_line_and_exit_code_one(self):
        stream = io.StringIO()
        with mock.patch("sys.stderr", io.StringIO()):
            with tempfile.TemporaryDirectory() as temporary:
                status = fo2build.main(["--game", temporary, "--out", temporary + "-out", "--check-game"],
                                       fo2build.Progress(stream))
        self.assertEqual(status, 1)
        self.assertRegex(stream.getvalue(), r"\[fo2build\] failed - ")

    def test_missing_arguments(self):
        with mock.patch("sys.stderr", io.StringIO()), self.assertRaises(SystemExit):
            fo2build.parse([])
        with mock.patch("sys.stderr", io.StringIO()), self.assertRaises(SystemExit):
            fo2build.parse(["--game", "x"])

    def test_install_record_is_json(self):
        with tempfile.TemporaryDirectory() as temporary:
            target = Path(temporary) / "r.json"
            fo2build.write_atomic(target, json.dumps({"keys": {"lift": "a"}}))
            self.assertEqual(json.loads(target.read_text())["keys"]["lift"], "a")


if __name__ == "__main__":
    unittest.main()
