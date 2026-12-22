"""The install stage's `gamedata` folder, on a synthetic game tree: hard links, the copy fallback, local saves."""

import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from tools.release import fo2build


def snapshot(root):
    return sorted((str(p.relative_to(root)), p.stat().st_mtime_ns, p.read_bytes() if p.is_file() else None)
                  for p in Path(root).rglob("*"))


def runtime_finds_data(cwd):
    """The runtime's findGamePath with no arguments, from `cwd`: a `gamedata` folder with the exe (any case)."""
    folder = Path(cwd) / "gamedata"
    return folder.is_dir() and any(p.name.lower() == "flatout2.exe" for p in folder.iterdir())


class GamedataTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.game = self.root / "game"
        self.out = self.root / "out"
        for relative, data in (("FlatOut2.exe", b"exe"), ("d3dx9_30.dll", b"dll"), ("filesystem", b"data.bfs"),
                               ("data.bfs", b"archive" * 100), ("data/menu/a.dat", b"a"), ("Data/Menu/b.dat", b"b"),
                               ("Savegame/Profile/save.dat", b"THE GAMES OWN SAVE")):
            path = self.game / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.out.mkdir()
        self.stream = io.StringIO()
        self.ctx = fo2build.Context(self.root / "kit", self.game, self.out, self.root / "work", 1,
                                    fo2build.Progress(self.stream))

    def install(self):
        return fo2build.install_gamedata(self.ctx, self.out)

    def test_files_are_hard_links_and_saves_are_local(self):
        before = snapshot(self.game)
        self.install()
        data = self.out / "gamedata"
        self.assertTrue(runtime_finds_data(self.out))
        for relative in ("FlatOut2.exe", "data.bfs", "data/menu/a.dat", "Data/Menu/b.dat"):
            self.assertTrue(os.path.samefile(self.game / relative, data / relative), relative)
        self.assertTrue((data / "Savegame").is_dir())
        self.assertFalse((data / "Savegame").is_symlink())
        self.assertEqual(list((data / "Savegame").iterdir()), [], "the game's own saves must not be copied")
        self.assertEqual(snapshot(self.game), before, "the game folder changed")

    def test_the_game_cannot_be_written_through_the_install(self):
        self.install()
        # a new save goes into the install's own Savegame/, never into the game's
        (self.out / "gamedata/Savegame/new.dat").write_bytes(b"new")
        self.assertFalse((self.game / "Savegame/new.dat").exists())

    def test_a_second_run_keeps_saves_and_changes_nothing(self):
        self.install()
        save = self.out / "gamedata/Savegame/device.cfg"
        save.write_bytes(b"mine")
        first = snapshot(self.out)
        self.install()
        self.assertEqual(save.read_bytes(), b"mine")
        self.assertEqual(snapshot(self.out), first)

    def test_a_changed_game_file_replaces_the_link_without_writing_the_game(self):
        self.install()
        (self.out / "gamedata/data.bfs").unlink()
        (self.out / "gamedata/data.bfs").write_bytes(b"stale")
        self.install()
        self.assertEqual((self.out / "gamedata/data.bfs").read_bytes(), (self.game / "data.bfs").read_bytes())
        self.assertEqual((self.game / "data.bfs").read_bytes(), b"archive" * 100)

    def test_symlinks_in_the_game_folder_become_links_to_the_real_files(self):
        elsewhere = self.root / "elsewhere"
        (elsewhere / "sub").mkdir(parents=True)
        (elsewhere / "sub/x.dat").write_bytes(b"x")
        (elsewhere / "f.dat").write_bytes(b"f")
        (self.game / "linked").symlink_to(elsewhere)
        (self.game / "file.dat").symlink_to(elsewhere / "f.dat")
        self.install()
        data = self.out / "gamedata"
        self.assertFalse((data / "linked").is_symlink())
        self.assertTrue(os.path.samefile(elsewhere / "sub/x.dat", data / "linked/sub/x.dat"))
        self.assertFalse((data / "file.dat").is_symlink())
        self.assertTrue(os.path.samefile(elsewhere / "f.dat", data / "file.dat"))

    def test_an_old_symlink_in_the_output_is_replaced(self):
        data = self.out / "gamedata"
        data.mkdir()
        (data / "data.bfs").symlink_to(self.game / "data.bfs")
        self.install()
        self.assertFalse((data / "data.bfs").is_symlink())
        self.assertTrue(os.path.samefile(data / "data.bfs", self.game / "data.bfs"))

    def test_a_recursive_link_and_a_link_into_the_output_are_refused(self):
        (self.game / "loop").symlink_to(self.game)
        with self.assertRaisesRegex(fo2build.BuildError, "overlap|Recursive"):
            self.install()
        (self.game / "loop").unlink()
        (self.game / "into").symlink_to(self.out)
        with self.assertRaisesRegex(fo2build.BuildError, "overlap"):
            self.install()

    def test_the_savegame_must_be_a_real_folder(self):
        data = self.out / "gamedata"
        data.mkdir()
        (data / "Savegame").symlink_to(self.game / "Savegame")
        with self.assertRaisesRegex(fo2build.BuildError, "not a real folder"):
            self.install()
        self.assertEqual((self.game / "Savegame/Profile/save.dat").read_bytes(), b"THE GAMES OWN SAVE")

    def test_where_linking_fails_the_files_are_copied(self):
        with mock.patch.object(fo2build.os, "link", side_effect=OSError("cross-device")):
            self.install()
        data = self.out / "gamedata"
        self.assertTrue(runtime_finds_data(self.out))
        for relative in ("FlatOut2.exe", "data.bfs", "data/menu/a.dat"):
            self.assertEqual((data / relative).read_bytes(), (self.game / relative).read_bytes())
            self.assertFalse(os.path.samefile(self.game / relative, data / relative))
        self.assertEqual(list(data.rglob("*.tmp")), [])
        # writing the copy does not write the game
        (data / "data.bfs").write_bytes(b"changed")
        self.assertEqual((self.game / "data.bfs").read_bytes(), b"archive" * 100)

    def test_the_space_for_a_copy_is_checked_before_any_copy(self):
        usage = mock.Mock(free=1000)
        with mock.patch.object(fo2build.os, "link", side_effect=OSError("cross-device")), \
                mock.patch.object(fo2build.shutil, "disk_usage", return_value=usage), \
                mock.patch.object(fo2build, "copy_atomic") as copy:
            with self.assertRaisesRegex(fo2build.BuildError, "only 0 MiB are free"):
                self.install()
        copy.assert_not_called()

    def test_the_key_covers_the_game_file_list(self):
        first = self.install()
        self.assertEqual(self.install(), first)
        (self.game / "extra.bfs").write_bytes(b"new")
        second = self.install()
        self.assertNotEqual(first, second)
        (self.game / "extra.bfs").write_bytes(b"newer size")
        self.assertNotEqual(self.install(), second)
        (self.game / "extra.bfs").unlink()
        self.assertEqual(self.install(), first)

    def test_run_install_writes_the_record_with_the_gamedata_key(self):
        kit = self.root / "kit"
        kit.mkdir()
        (kit / "manifest.json").write_text('{"platform": "linux-x64"}')
        binary = self.root / "fo2.x86_64"
        binary.write_bytes(b"binary")
        archive = self.root / "fo2recomp.bfs"
        archive.write_bytes(b"bfs")
        with mock.patch.object(fo2build, "install_files", return_value=[(binary, binary.name),
                                                                         (archive, "fo2recomp/fo2recomp.bfs")]):
            fo2build.run_install(self.ctx, binary, archive, {"lift": "l"})
        record = fo2build.json.loads((self.out / "fo2build-install.json").read_text())
        self.assertEqual(record["gamedata"], "gamedata")
        self.assertIn("gamedata", record["keys"])
        self.assertEqual(record["executable"], "fo2.x86_64")
        self.assertTrue(runtime_finds_data(self.out))
        self.assertTrue((self.out / "fo2recomp/fo2recomp.bfs").is_file())

    def test_a_stop_request_ends_the_linking(self):
        self.ctx.stop_file = self.root / "stop"
        self.ctx.stop_file.touch()
        with self.assertRaises(fo2build.Stopped):
            self.install()
        self.assertEqual(snapshot(self.game)[0][0], "Data")


if __name__ == "__main__":
    unittest.main()
