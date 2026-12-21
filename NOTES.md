# W1 notes: the Windows branch of the builder (round 2)

## What was tested, and how
`tools/release/wine_kit_test.sh <unpacked kit>` runs game-free checks of a win-x64 kit under Wine (throw-away
`WINEPREFIX` in `/tmp/opencode`), once from the kit's path and once from a hard-linked copy whose path has spaces
and a non-ASCII character: the kit's `python.exe -I` imports capstone and pefile from the kit and capstone
disassembles a buffer; `fo2build.py --dry-run`; `--check-game` on an empty folder, a wrong `FlatOut2.exe` and a missing
folder (exit 1, message); the cancellation tests (`tests/test_cancel.py`, run with the kit's Python against this checkout's
builder); the kit's CMake + Ninja + llvm-mingw (C, C++ and resource compiler and make program selected explicitly,
`-static` as `cmake/HostLink.cmake`) configure, build and run a C and a C++ hello project. When the kit carries
`tools/release/kit_selftest.py` (W2) it is run as `kit_selftest.py <kit root, Windows path>` in addition: adjust the call
if the driver's interface differs.

The test kit used here was assembled by hand under `build/wine-kit` (untracked) from the upstream llvm-mingw, CPython
embeddable, CMake and Ninja Windows releases pinned in `stage_deps.sh` and the capstone/pefile win_amd64 wheels, plus
`fo2build.py` and a `manifest.json` with `"platform": "win-x64"`. It is no artifact and has no game, no DXVK/FFmpeg/SDL.

## Findings fixed in `fo2build.py`
- `os.kill(pid, 0)` in the lock's `alive()` TERMINATES the process on Windows (any signal other than Ctrl+C/Break
  does): `alive()` now asks `OpenProcess`/`GetExitCodeProcess` there.
- `stop_tree()` stopped only the immediate tool on Windows. Each tool now runs in a Job Object of its own
  (`WindowsJob`, `KILL_ON_JOB_CLOSE`, through ctypes), so cancelling reaches Ninja and the compilers, and so does the
  builder being killed. Without a job (assignment refused) it falls back to `taskkill /T /F`, then `terminate()`.
- Paths given to CMake (`-D...=` values and the guest options file) use forward slashes on Windows
  (`cmake_path()`): a backslash is an escape in CMake strings (seen with the resource compiler path under Wine).
  POSIX output is unchanged.
- `Context.run` closes the tool's pipe after an interrupt (a ResourceWarning).
- The compile key hashes the text of `guest_flags`, `host_options` and `compile_stage_body`, so Linux compile keys
  change once with this edit (a Linux work folder compiles again once); the Linux command lines are identical.

## Findings for others (not fixed here)
- **The Windows kit lacks pefile's `ordlookup` package**: `stage_deps.sh` copies only `pefile.py` and `peutils.py`, but
  `import pefile` fails with `No module named 'ordlookup'`. It needs `tools/python/ordlookup/*.py` in `stage_deps.sh` and
  `allowlist.txt` (W2's / the integrator's files). The Wine test kit has it copied in by hand.
- A hello C++ program linked WITHOUT `-static` needs `libc++.dll`/`libunwind.dll` beside it: the game links `-static`
  (HostLink.cmake), so the install layout is right as it is; anything else the kit builds for Windows must do the same.
- `make_kit.py --dry-run` needs the `external/dxvk` and `external/imgui` submodules initialised; worktrees do not have them.

## Not covered
A real Windows machine (Ctrl+C delivery, console code page, long paths, Defender/AV file locking on the work folder, the
nested-job behaviour of old Windows); the full lift and build on the game under Wine (needs the full kit: the DejaVu
notice, the Rust Windows target for `bfstool-cli.exe`, `x86_64-w64-mingw32-gcc` for FFmpeg/DXVK).
