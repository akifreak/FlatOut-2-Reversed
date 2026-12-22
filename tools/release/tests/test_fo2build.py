"""Game-free tests of tools/release/fo2build.py: no game, no kit dependencies, no compiler."""

import hashlib
import io
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zipfile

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
            "tools/recomp/dll_catalog.py": "cached catalog",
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
                     "external/flatout2-portmaster/config/hooks.txt", "tools/recomp/dll_catalog.py",
                     "tools/recomp/lift_patches.py",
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

    def test_key_changes_with_lift_scheduler_source(self):
        kit, game = self.kit()
        base = self.key(kit, game)
        getsource = fo2build.inspect.getsource
        for driver in (fo2build.run_lift, fo2build.lift_layout, fo2build.lift_outputs_present):
            def changed_source(function):
                source = getsource(function)
                return source + "\n# changed\n" if function is driver else source

            with self.subTest(driver=driver.__name__), mock.patch.object(
                    fo2build.inspect, "getsource", side_effect=changed_source):
                self.assertNotEqual(self.key(kit, game), base)

    def test_key_tracks_step_mapping_and_order_but_not_progress_percentages(self):
        kit, game = self.kit()
        base = self.key(kit, game)
        mapping = fo2build.LIFT_FUNCTIONS
        swapped = {"exe-lift": mapping["dll-lift"], "dll-lift": mapping["exe-lift"]}
        with mock.patch.dict(mapping, swapped):
            self.assertNotEqual(self.key(kit, game), base)
        with mock.patch.object(fo2build, "LIFT_STEPS", fo2build.LIFT_STEPS[::-1]):
            self.assertNotEqual(self.key(kit, game), base)
        with mock.patch.dict(fo2build.LIFT_SHARE, {"exe-lift": 42}):
            self.assertEqual(self.key(kit, game), base)

    def test_key_changes_with_dll_catalog_algorithm(self):
        kit, game = self.kit()
        base = self.key(kit, game)
        with mock.patch.object(fo2build, "DLL_CATALOG_ALGORITHM", "future catalog"):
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


class LiftOnlyTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.kit = self.root / "kit"
        self.kit.mkdir()
        (self.kit / "manifest.json").write_text('{"platform": "linux-x64", "dry_run": true}')
        self.game = self.root / "game"
        self.game.mkdir()
        make_game(self.game, listing=["data.bfs"])
        self.enterContext(mock.patch.object(fo2build, "KIT", self.kit))
        self.enterContext(mock.patch.object(fo2build, "EXE_MD5", fo2build.md5_of(self.game / fo2build.EXE_NAME)))
        self.work = self.root / "work"
        self.args = ["--game", str(self.game), "--work", str(self.work)]
        self.lift_only = ["--stop-after", "lift"]
        self.stream = io.StringIO()
        self.progress = fo2build.Progress(self.stream)

    def test_parse_lift_only_without_out_and_reject_conflicts(self):
        args = fo2build.parse(self.args + self.lift_only)
        self.assertEqual(args.stop_after, "lift")
        self.assertIsNone(args.out)
        for extra in (["--dry-run"], ["--check-game"], ["--out", "out"]):
            with self.subTest(extra=extra), mock.patch("sys.stderr", io.StringIO()) as stderr:
                with self.assertRaises(SystemExit) as error:
                    fo2build.parse(self.args + self.lift_only + extra)
                self.assertEqual(error.exception.code, 2)
                self.assertIn(f"--stop-after lift cannot be combined with {extra[0]}", stderr.getvalue())

    def test_work_overlap_is_refused_before_entering_the_lock(self):
        for work in (self.game, self.game / "work", self.root):
            with self.subTest(work=work), mock.patch.object(fo2build, "Lock") as lock:
                with self.assertRaisesRegex(fo2build.BuildError, "--work .* overlap"):
                    fo2build.run(["--game", str(self.game), "--work", str(work), *self.lift_only], self.progress)
                lock.assert_not_called()

    def test_lift_only_works_without_kit_build_tools(self):
        with mock.patch.object(fo2build, "run_lift") as lift:
            status = fo2build.run(self.args + self.lift_only, self.progress)
        self.assertEqual(status, 0)
        lift.assert_called_once()
        self.assertIn("[fo2build] done 100 lift complete; the archive stage was not validated",
                      self.stream.getvalue().splitlines())

    def test_full_build_still_requires_all_kit_build_tools(self):
        args = self.args + ["--out", str(self.root / "out")]
        for tool in ("tools/cmake/bin/cmake", "tools/ninja/ninja", "tools/bfstool/target/release/bfstool-cli"):
            with self.subTest(tool=tool), mock.patch.object(fo2build, "run_lift") as lift:
                with self.assertRaisesRegex(fo2build.BuildError, f"not a complete kit: .*{Path(tool).name} is missing"):
                    fo2build.run(args, self.progress)
                lift.assert_not_called()
            path = self.kit / tool
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()

    def test_lift_only_resumes_at_the_first_missing_marker(self):
        steps = {name: mock.Mock() for name in fo2build.LIFT_STEPS}
        interrupted_step = fo2build.LIFT_STEPS[1]
        steps[interrupted_step].side_effect = [KeyboardInterrupt, None]
        args = self.args + self.lift_only
        state = fo2build.State(self.work / "state")
        with (mock.patch.dict(fo2build.LIFT_FUNCTIONS, steps),
              mock.patch.object(fo2build, "lift_key", return_value="key"),
              mock.patch.object(fo2build, "lift_outputs_present", return_value=True)):
            self.assertEqual(fo2build.main(args, self.progress), 130)
            self.assertIsNone(state.read("lift"))
            self.assertFalse((state.directory / "lock").exists())
            self.assertEqual(fo2build.main(args, self.progress), 0)
            self.assertTrue(state.is_done("lift", "key"))
            self.assertEqual(fo2build.main(args, self.progress), 0)
        for name, step in steps.items():
            self.assertEqual(step.call_count, 2 if name == interrupted_step else 1, name)

    def test_a_stop_request_interrupts_a_lift_and_the_retry_resumes(self):
        stop = self.root / "stop-1"
        steps = {name: mock.Mock() for name in fo2build.LIFT_STEPS}
        stopped_after = fo2build.LIFT_STEPS[1]
        steps[stopped_after].side_effect = lambda *a: stop.touch()   # the launcher asks while this step ends
        state = fo2build.State(self.work / "state")
        args = self.args + self.lift_only
        with (mock.patch.dict(fo2build.LIFT_FUNCTIONS, steps),
              mock.patch.object(fo2build, "lift_key", return_value="key"),
              mock.patch.object(fo2build, "lift_outputs_present", return_value=True)):
            self.assertEqual(fo2build.main(args + ["--stop-file", str(stop)], self.progress), 130)
            self.assertTrue(stop.exists())
            self.assertIsNone(state.read("lift"))
            self.assertFalse((state.directory / "lock").exists())
            self.assertEqual(fo2build.main(args + ["--stop-file", str(self.root / "stop-2")], self.progress), 0)
        self.assertTrue(state.is_done("lift", "key"))
        for name, step in steps.items():
            # the step that saw the stop finished (its marker stands) and is not repeated; the later ones ran once
            self.assertEqual(step.call_count, 1, name)

    def test_dll_catalog_relocates_before_calling_cached_driver(self):
        ctx = fo2build.Context(self.kit, self.game, None, self.work, 1, self.progress)
        original = self.game / fo2build.DLL_NAME
        layout = fo2build.lift_layout(ctx)
        dll_dir, scripts = layout["dll_dir"], layout["scripts"]
        relocated = dll_dir / fo2build.DLL_NAME
        with mock.patch.object(ctx, "py") as py:
            fo2build.lift_dll_catalog(ctx, {"dll": original})
        original_copy = dll_dir / "d3dx9_30.orig.dll"
        self.assertEqual(original_copy.read_bytes(), original.read_bytes())
        self.assertEqual(py.call_args_list, [
            mock.call(scripts / "prepare_module.py", original_copy, fo2build.DLL_BASE, relocated,
                      dll_dir / "reloc_seeds.json", log="lift-dll.log"),
            mock.call(self.kit / "tools/recomp/dll_catalog.py", layout["exe_dir"] / fo2build.EXE_NAME,
                      relocated, dll_dir, "--portmaster", scripts.parent, log="lift-dll.log"),
        ])


@unittest.skipUnless(shutil.which("bash"), "requires Bash to exercise lift.sh mode invalidation")
class DllCatalogModeTests(unittest.TestCase):
    def test_mode_change_or_missing_stamp_clears_only_dll_catalog_state(self):
        helper = Path(__file__).resolve().parents[3] / "tools/recomp/dll_catalog_mode.sh"
        for previous, mode in (("full", "cached"), ("cached", "full"), (None, "cached"), ("cached", "cached")):
            with self.subTest(previous=previous, mode=mode), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                dll_dir, gen = root / "DLL work", root / "gen"
                dll_dir.mkdir()
                gen.mkdir()
                stale = [dll_dir / name for name in ("lift.done", "jumptable_seeds.json", "seeds_all.json",
                                                     "catalog.json", "catalog_reachable.json")]
                stale.append(gen / "lw.done")
                preserved = [dll_dir / fo2build.DLL_NAME, dll_dir / "reloc_seeds.json", gen / "recomp_0000.c"]
                for path in stale + preserved:
                    path.write_text("test data")
                stamp = dll_dir / "catalog.mode"
                if previous:
                    stamp.write_text(previous + "\n")
                subprocess.run(["bash", "-euc", 'source "$1"; invalidate_dll_catalog_on_mode_change "$2" "$3" "$4"',
                                "mode-test", helper, dll_dir, gen, mode], check=True, timeout=30)
                self.assertEqual([path.exists() for path in [*stale, stamp]], [previous == mode] * (len(stale) + 1))
                self.assertTrue(all(path.exists() for path in preserved))


class DryRunKitTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("git") and shutil.which("patch"), "requires git and patch to assemble a kit")
    def test_dry_run_kit_contains_the_lift_inputs(self):
        root = Path(__file__).resolve().parents[3]
        submodules = ["external/" + name for name in ("pcrecomp", "flatout2-portmaster", "imgui", "dxvk")]
        status = subprocess.run(["git", "submodule", "status", "--", *submodules], cwd=root,
                                capture_output=True, text=True, timeout=30)
        if status.returncode != 0:
            self.skipTest("requires a Git checkout with the four pinned kit submodules")
        unavailable = [line.split()[1] for line in status.stdout.splitlines() if not line.startswith(" ")]
        if unavailable:
            self.skipTest("kit submodules must be initialized at their pins: " + ", ".join(unavailable))
        with tempfile.TemporaryDirectory() as temporary:
            result = subprocess.run([sys.executable, root / "tools/release/make_kit.py", "win-x64",
                                     "--out", temporary, "--dry-run"], cwd=root,
                                    capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stderr)
            with zipfile.ZipFile(Path(temporary) / "fo2-kit-win-x64.zip") as kit:
                self.assertTrue(json.loads(kit.read("manifest.json"))["dry_run"])
                self.assertIn(b"def _code_range(", kit.read("external/pcrecomp/tools/pe/pe_analyze.py"))
                self.assertIn("external/flatout2-portmaster/scripts/run_lift.py", kit.namelist())
                for name in ("hooks.txt", "skippable.txt"):
                    project_line = next(line for line in (root / "tools/recomp" / name).read_bytes().splitlines()
                                        if line.startswith(b"0x"))
                    self.assertIn(project_line, kit.read(f"external/flatout2-portmaster/config/{name}").splitlines())
                self.assertTrue({"tools/recomp/dll_catalog.py", "tools/recomp/lift_patches.py", "tools/recomp/lift-patches.txt",
                                 "tools/release/fo2build.py"}.issubset(kit.namelist()))


if __name__ == "__main__":
    unittest.main()
