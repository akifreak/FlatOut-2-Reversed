# NOTES-L1a: detection, paths, free space, prerequisites

Port of `launcher/src/{detect,paths,space}.cpp` to `tools/fo2launcher/core/src/{vdf,detect,paths,space}.rs`.

## Parity list (C++ test -> Rust tests), for LX

`launcher/tests/host_test.cpp` has four cases for these modules (plus `test_real_registry`, Windows only).

| C++ (`host_test.cpp`) | Rust twin(s) |
|---|---|
| `test_vdf` | `detect_vdf.rs`: `vdf_modern_and_old_formats`, `vdf_malformed_input_never_crashes`, `vdf_depth_limit_and_tree_shape`, `vdf_appmanifest_install_dir` |
| `test_linux_roots` | `detect_linux.rs`: `linux_roots_find_each_folder_once`, `linux_xdg_data_home_elsewhere`, `linux_flatpak_steam_and_installdir_escape`, `linux_nothing_there_no_home_unreadable_list` |
| `test_windows_logic` | `detect_windows.rs`: `windows_logic_with_a_fake_registry` |
| `test_real_registry` (Windows) | **No twin.** std cannot create registry keys. `empty_registry_holds_nothing` runs the real class on a missing key (Windows: `WindowsRegistry`, elsewhere the empty one). See open points. |
| `test_space` | `detect_space.rs`: `space_format_bytes`, `space_two_volumes`, `space_one_volume_adds_the_needs`, `space_unknown_ids_and_unreadable_space`, `space_real_probe` |

`paths.cpp` had no case in `host_test.cpp`; new tests in `detect_paths.rs` (`dirs_*`, `builder_and_kit_discovery`,
`settings_round_trip`, `argv_and_args`, `stop_file_is_unique_and_absent`, `plausible_and_overlap`,
`launch_game_runs_in_out_dir`). The prerequisites are new: `detect_prereq.rs`.

The VDF fixtures are real files under `core/tests/fixtures/detect/`; the game trees are built in a `tempfile` dir
(they need non-ASCII names and a symlink). No game data is involved (a dummy `FlatOut2.exe` holds `x`).

## API notes (changes against the C++ signatures)
- `vdf`: `parse_vdf(&str) -> (VdfNode, well_formed)`, `parse_vdf_bytes(&[u8])`; `steam_library_paths` and
  `steam_install_dir` take bytes (a file that is not UTF-8 is read as far as it makes sense).
- `paths`: `Dirs { config, data, cache }` with `Dirs::system()`, `Dirs::from_env(env_fn, windows)` and
  `Dirs::under_root(root)` for `--data-dir` (`<root>/{config,data,cache}`); `kits_dir()`, `work_dir()`,
  `install_dir()`, `downloads_dir()`, `settings_file()`. The cache dir on Windows is `%LOCALAPPDATA%\fo2recomp\cache`
  (downloads in `...\cache\downloads`; `docs/launcher.md` says `...\fo2recomp\downloads`: the integrator decides).
  `default_settings(&Dirs, builder_hint)`, `load_settings(&Dirs, &mut Settings)`, `save_settings(&Dirs, &Settings)`.
  `find_builder(start)` takes a folder; `find_builder_near_exe()` starts at the executable.
  `new_stop_file(work) -> Result<String, String>`, `launch_game(out, Option<exe_name>) -> Result<(), String>`.
- `detect`: `Registry` trait, `EmptyRegistry`, `make_system_registry()`, `DetectEnv<'a>` (registry is
  `Option<&dyn Registry>`), `detect_games`, `has_flatout2_exe`.
- `space`: `SpaceProbe` trait, `check_free_space(work, install, need_work, need_install, &dyn SpaceProbe)`,
  `system_space_probe()`. Free bytes on Linux come from `df -Pk` (no libc crate); on Windows from
  `GetDiskFreeSpaceExW`; the Linux volume id is the device number (`MetadataExt::dev`).
- Prerequisites live in `detect.rs`, to avoid a new module (lib.rs is the integrator's):
  `check_prerequisites(interpreter, windows, &dyn SystemProbe) -> Vec<String>` (one plain sentence per missing item,
  empty = fine). `RealSystem` is the real probe: the app's `--self-check` calls
  `check_prerequisites(&settings.interpreter, cfg!(windows), &RealSystem)` and hands the **same** interpreter string to
  the runner. Checked: the interpreter starts and is >= `MIN_PYTHON` (3.8: `fo2build.py` uses `unlink(missing_ok=True)`,
  nothing in it needs newer); `python3 -I -c "import capstone, pefile"` (if it fails, each module is tried alone to
  name the missing package); `clang` and `clang++` on `PATH`; `libvulkan.so.1` via `ldconfig -p`, then
  `LD_LIBRARY_PATH` and the standard library folders. Windows: nothing beyond the kit.

## Windows registry
`detect::winreg` (`cfg(windows)`) declares `RegOpenKeyExW`, `RegQueryValueExW`, `RegEnumKeyExW`, `RegCloseKey` itself
(`#[link(name = "advapi32")]`) and `space` declares `GetDiskFreeSpaceExW`: std only, no `winreg`/`windows-sys`.
**This code has not been compiled or run here**: the target `x86_64-pc-windows-gnu` is not installed in this checkout.
Please run `cargo check --target x86_64-pc-windows-gnu` (and the tests under Wine) before the merge.

## Open points for the integrator
- No new crate is needed.
- Windows `volume_id` returns the lower-cased drive/UNC prefix (like the C++ one).
