# NOTES-L3 (round 4, package L3: the launcher in CI, stop file, Play, detection, free space)

For the integrator: move what is useful into `docs/launcher.md` ("Cancellation", "Finding the game", "Deferred", new "CI")
and `docs/release.md` (the pin), then delete this file in the merge commit.

## 1. CI that fails closed

- `tools/release/sdl3.pin`: `SDL3_VERSION=3.4.22`, `SDL3_SHA256=60311d7e...9427` (SHA-256 of `SDL3-3.4.22.tar.gz`). The value
  is from the official release `release-3.4.22` of libsdl-org/SDL: the tarball was downloaded and hashed, and it equals the
  `digest` GitHub's API shows for that asset (no SHA256SUMS file exists on that release). No user data was in any request.
- `tools/release/stage_deps.sh` (`sdl()` only): reads the pin, downloads the tarball and refuses to unpack it unless the
  checksum matches. The negative path of this function was not run (the whole script needs the kit's prerequisites); the same
  check in `launcher/ci/build_sdl3.sh` was run with a wrong pin and refuses (`exit 1`, nothing unpacked).
- `launcher/CMakeLists.txt`: `-DFO2_LAUNCHER_REQUIRE_ALL=ON` turns every silent skip (SDL3 missing, ImGui missing, no Python,
  no pin) into `FATAL_ERROR`, and an SDL3 whose version is not the pin is an error (a warning when the option is off). Tested:
  wrong pin, `CMAKE_DISABLE_FIND_PACKAGE_SDL3`, a missing ImGui dir each stop configure with the option on and only print a
  status line with it off.
- `launcher/ci/`: `build_sdl3.sh <linux|windows> <prefix> <scratch>` (pinned source, checksum, builds SDL3 as `stage_deps.sh` does:
  same flags, llvm-mingw clang for Windows), `fetch_llvm_mingw.sh` (llvm-mingw 20260826 ucrt, the kit's version; its SHA-256
  `cee8d2ce...5a65` was checked against a real download, which equals GitHub's digest), `mingw-toolchain.cmake`,
  `run_tests.py` (the test runner of the Windows bundle, also usable on Linux).
- `.github/workflows/launcher.yml` (read-only, `push: main` + `workflow_dispatch`): job `linux` (ubuntu-24.04: ImGui submodule
  initialised explicitly, SDL3 from the pin, launcher with REQUIRE_ALL, ctest incl. the offscreen window smoke, then the Windows
  cross build with llvm-mingw, artifact `launcher-win-tests` = four exes, SDL3.dll, `fake_builder.py`, `run_tests.py`); job
  `windows` (windows-latest: downloads only that artifact, `python -I run_tests.py <bundle>`).
  **actionlint is not installed here and was not run** (no package installs); the file parses as YAML and was read against
  `release.yml`'s conventions. The first real run is the push after the round. The `windows` job's offscreen window step falls
  back from SDL's `offscreen` to its `dummy` driver and prints which one was used.
- Test inputs: `runner_test` takes the interpreter and fake builder from `FO2_TEST_PYTHON` / `FO2_TEST_FAKE` (the build-time
  paths stay the default), so binaries built on Linux run on the Windows runner. `fo2_launcher --report <file>` writes the
  headless result line (the Windows exe has no console); a smoke run with `--autostart build` now exits 1 unless the build
  reached `done`.

## 2. Stop file and Play (to W4's interface as the plan fixes it)

- `fo2::new_stop_file(work, error)` -> `<work>/state/stop-<pid>-<unix ms>`, creates `<work>/state`, never returns an
  existing name. The GUI creates one per Build (`Settings::stop_file`, never saved), passes `--stop-file <path>`
  (`build_args`), and hands it to `Runner::set_stop_file()`. Not passed for `--check-game` or `--dry-run`.
- Cancel = create the file (content `stop\n`), wait `cancel_timeout_ms` (20 s), then kill; a second Cancel kills at once. No
  SIGTERM/soft kill is sent when the file was written (a run without a stop file, i.e. a check, still gets SDL's soft stop).
  The launcher removes its own file after the run ended; the builder never deletes it. Window close during a build uses
  the same path.
- `fake_builder.py --stop-file`: exits 130 with `failed - interrupted; run again to resume` at once if the file exists at start,
  otherwise polls it between lines and while waiting. Scenarios: `slow` (file, SIGTERM), `polite` (file only: ignores signals,
  as on Windows), `stubborn` (nothing). Tests: file-driven cancel (`polite`, `slow`), forced kill after the timeout, file present
  before start, unique names, argv contents.
- Play: `fo2::launch_game(out, error)` starts `<out>/fo2.x86_64` (`FlatOut2.exe` on Windows), working directory `<out>`, no
  arguments, the launcher's environment, detached. A missing exe gives "The game is not installed yet: <path> does not exist."
  (not an SDL error). Linux test: a script records `pwd` and `$#`. **W4's NOTES-W4.md was not available**: if it names other
  arguments, environment or working directory, change `launch_game` only. The Play button still shows after a successful build
  only; it does not check for `gamedata`.

## 3. Detection (`fo2/detect.h`, no SDL)

- Steam app id **2990** (store.steampowered.com/app/2990/ is "FlatOut 2", fetched without any user data); the fallback install
  folder name is `FlatOut 2`.
- `parse_vdf` is tolerant (comments, `\\ \" \n \t`, unquoted tokens, CRLF, stray or missing braces, cut-off or binary text, depth
  limit 32; returns what was read). `steam_library_paths` reads both formats (`"1" "D:\\Lib"` and numbered sections with `"path"`),
  `steam_install_dir` reads `AppState/installdir`. An `installdir` with a separator or `..` is replaced by the default name.
- Linux roots: `~/.steam/steam`, `~/.steam/root`, `$XDG_DATA_HOME|~/.local/share/Steam`, the Flatpak Steam, each with its
  `libraryfolders.vdf` libraries; `~/GOG Games/*` (and `*/game`), `~/Games/Heroic/*`, `~/Games/*` (Lutris default), Wine
  prefixes (`~/.wine`, `~/Games/*`, Heroic's `Prefixes/*/*`) with `drive_c/GOG Games/*`,
  `drive_c/Program Files (x86)/GOG Galaxy/Games/*` and the prefix's Steam. Not read: Heroic's `installed.json` and Lutris'
  database (best effort, the dialog is the real answer).
- Windows (logic runs on every platform with a fake): `HKCU\Software\Valve\Steam` `SteamPath`, `HKLM\SOFTWARE\WOW6432Node\Valve\Steam`
  `InstallPath`, `<ProgramFiles>\Steam`; every subkey of `HKLM\SOFTWARE\WOW6432Node\GOG.com\Games` with its `path`;
  `<ProgramFiles>\GOG Galaxy\Games\*`. `Registry` is an interface; the real one is compiled on Windows only (64-bit view,
  REG_SZ/REG_EXPAND_SZ, UTF-8 conversion).
- A candidate is a folder that exists and holds `FlatOut2.exe`, deduplicated by canonical path (the `~/.steam/steam` symlink
  is one folder). The GUI lists them under "Found on this PC" (click = fills the game field = the normal debounced
  `--check-game`); nothing else is read from a candidate.
- Tests (`host_test`): fixture trees under a temporary fake home (Steam default and second library with an umlaut path and a
  manifest, symlink, Flatpak, XDG, GOG incl. `game/`, Heroic, Lutris, Wine prefixes, decoys), a fake registry, malformed VDF.

## 4. Free space (`fo2/space.h`, no SDL)

- `check_free_space(work, install, need_work, need_install)`: `std::filesystem::space` of the nearest existing parent; the
  volume id is `st_dev` (POSIX) or the drive/UNC root (Windows; a mounted folder on another volume counts as the same drive,
  which is only stricter; unknown ids count as one volume). One volume: needs are summed against that volume's free space.
  Messages are plain ("... need about 12.9 GB together, but only 11.8 GB is free. Free up about 1.1 GB or choose a folder on
  another drive."). Unreadable free space does not block (`checked=false`, a message).
- **PROVISIONAL constants** `kProvisionalWorkBytes = 8 GiB`, `kProvisionalInstallBytes = 4 GiB` in `space.h`, to be replaced by
  G's measured peak disk. Basis: `build/gen` alone is 324 MB, the archive is 2.4 GB, the game is about 3.5 GB (a copy
  fallback for `<out>/gamedata`, W4, would add that to the install folder; not included). T0 gave no sizes.
- The GUI shows the message under the folders (red when not enough), recomputes on change and every 3 s while idle, and
  disables Build when `!ok` (not for `--dry-run`).

## What was run

Linux: `cmake -S launcher -B build/launcher -DFO2_LAUNCHER_REQUIRE_ALL=ON`, build (no warnings) and ctest (4 tests) pass; also
against SDL3 built by `launcher/ci/build_sdl3.sh` from the pin. Windows: cross build with `/opt/llvm-mingw` (local, not the CI's
20260826 download) against SDL3 built from the pin: builds without warnings; **all tests and the window smoke pass under Wine
11.23** with the Windows embeddable Python 3.12.10, including the real registry class on a key the test creates and the
stop-file cancel with a signal-ignoring builder. Wine found three test bugs that are fixed (UTF-8 paths in the host test, an open
`ifstream` during `remove`, Windows soft-stop assumptions).

## Not verified / gaps

- **Nothing ran natively on Windows.** Unverified there: the real registry reading of Steam/GOG keys (only a self-made key under
  Wine), `launch_game` on a real `FlatOut2.exe`, the stop file on NTFS with a real builder, the `offscreen`/`dummy` driver on the
  runner, `fs::space` and the drive id on UNC/mounted folders, long paths.
- The soft stop without a stop file on Windows is still undefined: under Wine it ends the process at once (`outcome=Unexpected,
  exit=1`); the launcher only uses it for the short `--check-game` run now. Linux forced-kill cleanup is W4's stretch item.
- `launcher.yml` and the `stage_deps.sh` checksum branch have not run in CI; no actionlint.
- Detection does not read Heroic's/Lutris' own databases and has no GOG-Linux native registry equivalent.
- Suggested doc edits: `docs/launcher.md` "Deferred" list loses "the launcher in CI" (it is in CI, still not in the kit) and
  "Steam and GOG detection in code"; Steam app id line "confirm before coding" is settled (2990).
