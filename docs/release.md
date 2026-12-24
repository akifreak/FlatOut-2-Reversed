# Experimental release kits (format 1)

A kit is a flat-root archive, `fo2-kit-linux-x64.tar.zst` or
`fo2-kit-win-x64.zip`. Extract each kit into its own writable directory. CI
never needs a copy of the game. A source-only local dry run has the same
layout but omits the CI-built dependencies; it cannot build the game.

## Layout

| Path relative to kit root | Origin and purpose |
|---|---|
| `manifest.json` | Kit identity and payload checksums, described below. |
| `LICENSES.txt` | Project and third-party notices from the distribution inputs. |
| `CMakeLists.txt`, `cmake/`, `src/` | This checkout's host and guest CMake projects and readable C and headers. |
| `tools/recomp/*_guest.c`, `tools/recomp/include/`, `tools/recomp/readable_targets.sh`, `tools/recomp/readable_guest.py` | Adapters, shared headers and registration/filter logic. The registry's `.sh` file is data for CMake. |
| `tools/recomp/dxvk/`, `tools/recomp/win64/` | Project DXVK glue and Windows compatibility source/headers. |
| `tools/recomp/lift_patches.py`, `tools/recomp/lift-patches.txt` | Apply the instruction rewrites to the player's lift. |
| `tools/recomp/data/make_recomp_archive.py`, `tools/recomp/data/fo2recomp/fo2recomp.bfs` | Archive-generation script and the checked-in CC0 pad-icon archive. |
| `tools/release/fo2build.py` | Player-side entry point, supplied by WP E2. |
| `external/flatout2-portmaster/{scripts,config}/` | Portmaster Python lift drivers, including `scripts/lw/` and the two header generators. `config/hooks.txt` and `config/skippable.txt` already include the project's additions. |
| `external/flatout2-portmaster/{runtime,third_party}/` | Runtime source after applying the runtime patches in CI, including the two virtual-keyboard headers and stb. The two generated headers and unused GLES/SDL2 SDK files are omitted. Stage these trees at `build/src/{runtime,third_party}` in the player's workspace. |
| `external/pcrecomp/` | The Python x86 lifter modules and guest ABI headers, with all pcrecomp patches applied in CI. Set `PCRECOMP` to this directory when invoking the portmaster scripts. |
| `external/imgui/` | Dear ImGui core and its D3D9 backend from the pinned submodule. |
| `deps/sdl3/include/SDL3/`, `deps/ffmpeg/include/{libavcodec,libavutil}/`, `deps/vulkan/include/` | SDL and FFmpeg headers matching the CI-built libraries, and the Vulkan C headers from DXVK's Vulkan-Headers pin. |
| `tools/cmake/`, `tools/ninja/` | Upstream CMake CLI and shared modules in their normal layout, and the Ninja executable. |
| `tools/bfstool/target/release/bfstool-cli` (Linux), `tools/bfstool/target/windows/release/bfstool-cli.exe` (Windows) | Binary built from the vendored Rust crate, at the exact path the archive script expects. |

Platform-specific paths:

| Linux x64 | Windows x64 |
|---|---|
| `deps/sdl3/lib/libSDL3.so` and `libSDL3.so.0` | `deps/sdl3/lib/libSDL3.dll.a` and `deps/sdl3/bin/SDL3.dll` |
| `deps/ffmpeg/lib/libavcodec.so.62` and `libavutil.so.60` | `deps/ffmpeg/bin/avcodec-62.dll` and `avutil-60.dll` |
| `deps/dxvk/include/dxvk/` and `deps/dxvk/lib/libdxvk_d3d9.so` and `libdxvk_d3d9.so.0` | `deps/dxvk/bin/d3d9.dll` and `dxgi.dll` |
| `tools/cmake/bin/cmake`, `tools/ninja/ninja` | `tools/cmake/bin/cmake.exe`, `tools/ninja/ninja.exe` |
| System Clang/Clang++, Python with capstone and pefile, and Vulkan driver; Ubuntu 24.04 glibc baseline | `tools/llvm-mingw/bin/` (native Windows toolchain, including sysroot), `tools/python/python.exe` (embeddable CPython with capstone, its DLL, and pefile beside it) |

CI builds patched DXVK from `external/dxvk` and `tools/recomp/dxvk-patches`,
SDL3, the VP3-only shared FFmpeg and bfstool-cli. It stages the upstream tool
distributions for CMake, Ninja, and (Windows only) llvm-mingw and Python. The
Linux DXVK build can use pkg-config pointing at the CI-built SDL3; there is
no pkg-config requirement for the kit's player-side build.

## Player build

1. Validate the original `FlatOut2.exe` (2.1.0.9, MD5
   `1f8cae2b47276ca134750ba438aa35ca`), `d3dx9_30.dll` and the game archives
   from `filesystem` and optional `patch`. Check that every listed archive
   exists and that the required menus and language files can be read. An
   incomplete install is an error, including when there are no archives:
   do not select the archive script's icons-only fallback.
2. Follow `lift.sh`'s seed/catalog passes for the EXE and relocated DLL,
   filter the DLL to reachable functions, lift both and apply the lift
   patches and double-precision x87 local-window annotations. Skip
   Ghidra entirely. Generate `build/gen/nfs_lw.h` and
   `build/include/fo2_lift_patches.h`; use portmaster's
   `scripts/make_exe_profile.py` and `scripts/make_text_tables.py` for
   `build/include/fo2_exe_profile.h` and `fo2_text_tables.h`.
3. Use `cmake/guest` with Ninja, writing `guest-options.txt` in the guest
   binary directory from the matching platform's `build_guest` flags.
   The guest project needs the local `build/gen/*recomp_*.c`, including the
   DLL, dispatch and import units; its Python filter removes originals of
   registered readable functions. Read its `guest-objects.txt` and copy it to
   the host binary directory. There is no need to run `guest-objects.sh`.
4. Configure the root host project with `FO2_BUILD_TESTS=OFF`,
   `FO2_BUILD_RUNTIME=ON`, `FO2_LINK_HOST=ON`, and `FO2_KIT_DEPS` set to the
   absolute `deps` path. `Runtime.cmake` requires the patched runtime at
   `build/src/runtime` and the generated headers at `build/include`; it
   compiles against the installed headers and `HostLink.cmake` links the
   authoritative guest object list. On Linux this uses the kit's SDL3 and
   DXVK, and loads the kit's FFmpeg at runtime. On Windows put the SDL3,
   DXVK and FFmpeg DLLs beside `FlatOut2.exe`. Make the Linux SDL3 and DXVK
   libraries visible to the dynamic loader.
5. Use `tools/recomp/data/make_recomp_archive.py` to generate the game's
   `fo2recomp/fo2recomp.bfs` beside the result, in a directory separate from
   the input install. Only the player's builder reads the original archives.

`build.sh` and `build-win64.sh` check local lift headers before doing
anything, prepare/patch the runtime, run shell or CMake guest compiles,
prepare dependencies, compile/link the host, then package the game archive.
CI does not run either script: it prepares the runtime and dependencies
independently, and keeps no `build/` paths in the kit. `build/lift` and
`build/lift_d3dx` analysis, `build/gen`, `build/include` and compiled game
objects are all generated locally. No game, Git, Bash, patch tool or Rust
compiler is fetched by the player-side builder.

Use a content-addressed lift key covering both original binaries, patched
pcrecomp, effective portmaster config, all lift scripts (including the
builder's lift orchestration), Python decoder dependency versions, and the
lift patch data and implementation. Hash relative input names and bytes
unambiguously. Publish completion atomically after all lift outputs are
present; an interrupted run must not count as complete. Compile and archive
stages have their own keys.

## The builder: `tools/release/fo2build.py`

Run from the unpacked kit with the Python that has capstone and pefile (the kit's `tools/python` on Windows):

    python3 tools/release/fo2build.py --game <folder> --out <install dir> [--jobs N] [--work <dir>]
    python3 tools/release/fo2build.py --dry-run          # stages, reads and writes; no game needed
    python3 tools/release/fo2build.py --game <folder> --check-game

`--work` defaults to `<kit>/work`; it holds everything derived from the game (`build/{lift,lift_d3dx,gen,include,src,
cmake}`, `state/`, `logs/`, `tmp/`, `archive/`). The kit itself stays unchanged, which is why the CMake projects take
`FO2_BUILD_DIR` (default `<source>/build`, the old behaviour): the builder passes `<work>/build`. Temporary files of the
child tools go to `<work>/tmp`; `--out` and `--work` inside the game folder, or the game folder inside them, are refused.

Progress lines on stdout, one per line, flushed: `[fo2build] <stage> <percent|-> <message>`. Stages: `validate`, `lift`,
`compile`, `archive`, `install`, then `done`; `plan` (dry run) and `failed` (the message, also on stderr, exit code 1;
130 after an interrupt). A `-` line with "(running, N s)" is a heartbeat of a long step. Tool output is in
`<work>/logs/*.log`.

Keys (SHA-256, names and contents length-prefixed) and completion records `<work>/state/<stage>.json`, written
atomically after the stage's outputs exist:

| Stage | Key covers |
|---|---|
| lift | both binaries, all of `external/pcrecomp`, portmaster `scripts/` and `config/`, `lift_patches.py`, `lift-patches.txt`, capstone and pefile versions, Python minor version, the source of the builder's lift functions |
| compile | the lift key, platform, flags, compiler/CMake/Ninja versions, the kit's `CMakeLists.txt`, `cmake/`, `src/`, `tools/recomp/`, imgui, runtime, third_party, pcrecomp runtime headers and `deps/`, the compile functions |
| archive | `filesystem`/`patch`, size and modification time of each archive (they are gigabytes), the archive script, the pad icons, the packer binary |

The lift also keeps a marker per step (`exe-catalog`, `exe-lift`, `dll-catalog`, `dll-lift`, `lw`, `headers`); an
interrupted run resumes at the first step without a marker and starts from nothing when the key differs. Tools run in
their own process group and are stopped on SIGINT/SIGTERM. Windows: the Windows paths and `.exe` names are coded after
`build-win64.sh` but have not been run.

Install layout: Linux `fo2.x86_64` with RUNPATH `$ORIGIN/lib`, `lib/` (SDL3, DXVK, FFmpeg), `fo2recomp/fo2recomp.bfs`,
`LICENSES.txt`, `fo2build-install.json` (the three keys); the FFmpeg path compiled into the exe is the kit's, the bare
soname in `lib/` is the fallback. Windows: `FlatOut2.exe` with the SDL3, FFmpeg and DXVK DLLs beside it. The host build
sets `FO2_WERROR=OFF` so a newer compiler's warnings cannot stop a player's build.

### Windows branch of the builder, under Wine (round 2)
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

#### Fixed in `fo2build.py`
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


Not covered: a real Windows machine (Ctrl+C delivery, console code page, long paths, antivirus locks on the work folder, nested jobs on old Windows) and the full lift and build on the game under Wine, which needs the full Windows kit (blocked here by the DejaVu notice, the Rust Windows target for `bfstool-cli.exe` and `x86_64-w64-mingw32-gcc`).

### Developer option: lift only (round 3)

`python3 tools/release/fo2build.py --game <folder> --work <dir> --stop-after lift`, from an unpacked kit (a
`make_kit.py --dry-run` source-only kit is enough; it needs Python with capstone and pefile), validates the game and
runs the lift only: no compile, archive or install. It rejects `--out`, `--dry-run` and `--check-game`, and ends with a
`done` line that says the archive stage was not validated. The game and work folders must not overlap (checked in every
mode now). The usual lift key, completion record and step markers apply, so a retry resumes and a later full build
with the same work folder reuses the lift. The key covers the scheduler, the step mapping and order, the output layout and
the completeness check; updating to it costs one fresh lift per work folder. The launcher never passes this option.

### The DLL catalog (round 3)

The builder and `tools/recomp/lift.sh` catalog `d3dx9_30.dll` through `tools/recomp/dll_catalog.py`: pcrecomp's own discovery passes and Portmaster's reachable filter run unchanged, but decoded instruction data is cached and shared across passes. The output is identical to the old two passes (parsed JSON of the reachable catalog, byte for byte for the full catalog and the seeds), measured on the real DLL: discovery 415 s instead of 2,076 s and 5.3 GB peak instead of 25.9 GB. The kit ships the script; the lift key hashes its contents and the algorithm name. `FO2_DLL_CATALOG=full tools/recomp/lift.sh` selects the original passes as an oracle; switching routes clears the DLL catalogs, the merged and jump-table seeds and the x87 marker, keeps the relocated DLL, regenerates the DLL units and reapplies the x87 window (`build/lift_d3dx/catalog.mode` records the route).

### Releases, drafts and the gate (run 2)

**No nightlies.** A push to main builds and tests the kits and launchers in CI (artifacts for 14 days) and publishes
nothing; there is no schedule, no promotion and no pruning. A release exists only as `vX.Y.Z`, created on purpose:

`Actions → Release kits and drafts → Run workflow` with `version = X.Y.Z` builds main's head and creates two **drafts**
(`release.yml`; the workflow never publishes, never sets latest, never deletes):

| Release | Tag | Kind | Assets |
|---|---|---|---|
| player | `vX.Y.Z` | draft, later a published release (latest) | exactly `FlatOut2Recomp-Launcher-x86_64.exe` and `...AppImage` |
| kit | `kit-<full commit>` | draft, later a published prerelease (never latest) | the 9 kit files and `SHA256SUMS` (10 assets); with the signature 11 |

The kit's `SHA256SUMS` has 11 lines (the nine kit files and the two launchers) and is the one source of every hash; the
player release has no `SHA256SUMS`. The FFmpeg source stays beside the FFmpeg binaries in the kit release for the LGPL.

- **Refusals** (`tools/release/draft_check.sh`, in `preflight` before any build and again before the first write): the
  version is not `X.Y.Z`, the ref is not main, the commit is not main's head, or `vX.Y.Z` / `kit-<commit>` exists as a
  draft, release or Git tag. An API error is a refusal, never "absent".
- **Flags**: kit draft + prerelease + `--latest=false`; player draft, not a prerelease, `--target <commit>`. The draft job
  downloads both drafts' assets and compares them byte for byte with the files it uploaded, and keeps those files as the
  artifacts `draft-kit` and `draft-player` (14 days).
- **The gate** (`tools/release/gate.sh X.Y.Z [game dir]`, dev only, never in a kit) runs against the drafts. A draft is
  invisible to the read-only token, so by default it finds the newest successful `workflow_dispatch` run titled
  `draft vX.Y.Z`, takes its `head_sha` as the commit and downloads `draft-kit` and `draft-player` (token from
  `~/.config/fo2recomp/github-token`, `Actions: read`, sent only to `api.github.com`; no write token anywhere in the
  loop). `GATE_GH_AUTH=1` reads the drafts through `gh` with the maintainer's login instead (for the maintainer, never
  the loop). The gate checks both sets with `release_check.sh` (without `--require-signature`: the signature does not exist
  yet) and `check_kit.py`, builds the Linux kit on the real game (peak memory and disk sampled), runs `smoke.sh linux` and
  `race` on the installed game, builds under Wine and runs `smoke.sh win64` (the race under Wine is a reported gap if Wine
  rejects the trace path), runs the installed game as the launcher starts it (`smoke.sh installed <out>`), and compares
  the two work folders' `gen`/`include` (counts only; any unexplained difference blocks). It does what the launcher does
  with the kit, using the hash-verified kit from the draft: it unpacks `fo2-kit-linux-x64.tar.zst` and runs its
  `tools/release/fo2build.py` under the player's `env -i` environment. The launcher itself is exercised by `--version` and
  `--self-check`. The launcher cannot see drafts, so its download and verify path and `--check-update` are not part of the
  gate: `publish.sh` runs the published AppImage's `--check-update --data-dir <fresh>` (it must print exactly
  `update: none (same commit)`), and the launcher's own tests cover the rest.
- **GATE_BASE** must point to a real disk (the default `/tmp/opencode/gate` is a tmpfs; the gate wants 60 GB free);
  `GATE_SKIP_WINE=1` gives a partial gate (exit 3). `report.txt` stays local.
- **The gate's Python.** The launcher runs with `GATE_LAUNCHER_PATH` (default `/usr/bin:/bin`; the loop sets
  `<repo>/.venv/bin:/usr/bin:/bin`, because the machine's system Python has no capstone or pefile). The report records the
  interpreter the launcher will find (resolved path, version, venv or not, capstone and pefile versions) and, for a venv,
  "player prerequisite emulated by a venv". No system packages are installed for the gate.
- **Signing and publication are the user's.** The private key is the user's alone. The public key,
  `tools/release/minisign.pub`, is a minisign 2 **SLH-DSA** key, committed and compiled into the launcher. After a green
  gate the user signs `SHA256SUMS` in the kit draft locally:
  `minisign -S -x SHA256SUMS.minisig -m SHA256SUMS` (the `-x` is needed: minisign 2 would write `.minisig2`; the asset
  must be named `SHA256SUMS.minisig`, the 11th kit asset) and runs `bash tools/release/publish.sh X.Y.Z`. It checks the
  drafts, verifies the signature (`minisign -V -p tools/release/minisign.pub -x SHA256SUMS.minisig -m SHA256SUMS`),
  re-checks with `release_check.sh --require-signature` (exactly 11 kit assets), publishes the kit release (prerelease,
  not latest), then the player release (latest), checks both through the public endpoint and runs the check-update above.
  The signature covers the exact bytes of `SHA256SUMS`; it must be uploaded unchanged. A missing verifier with
  `--require-signature` is exit 2, never a silent pass. The loop never signs, publishes, undrafts or deletes a release or
  tag, and never runs `publish.sh`.
- `release_check.sh <player dir> <kit dir> <tag vX.Y.Z> <full commit> [--require-signature]` replaces the old `promote_check.sh`: exact asset
  sets, every hash, both manifests' `git_commit` and `dry_run`, the in-archive manifests and LICENSES against the external
  ones, the AppImage's ELF/type-2 magic, the exe's `MZ` and PE machine x86-64.
- Windows is tested under Wine and in the game-free native dry run, not on a Windows PC.

### Cancel, the playable install and the supervisor (round 4)

- `fo2build.py --stop-file <path>`: the launcher picks a unique path per start (`<work>/state/stop-<pid>-<time>`), creates the file to cancel and never reuses an old path. The builder never deletes it. If it exists at start the builder exits 130 before touching the work folder. While a tool runs a reader thread drains its output and the main loop looks at the stop file every 0.25 s; between steps (validation per archive, lift steps, stages, archive stage, each install file) it looks too. A stop ends the tool tree (`stop_tree`, a Job Object on Windows) and exits 130; completed lift steps stay done. SIGTERM takes the same path.
- The install builds `<out>/gamedata`: hard links to every game file (a copy when linking is impossible, with the free space checked first), `Savegame` real and local; the game folder is only read. The key `keys.gamedata` in `fo2build-install.json` hashes the game's file names and sizes. **Starting the game:** `<out>/<executable named in fo2build-install.json>` (`fo2.x86_64` or `FlatOut2.exe`), working directory `<out>`, no path arguments (known flags: `--windowed`, `--cap30/--cap60/--cap=N`, `--lang=xx`), the launcher's environment, no `LD_LIBRARY_PATH` needed on Linux. Do not write into `gamedata/` except `Savegame/`.
- Linux: each tool runs under a supervisor (`fo2build.py --supervise <tool>`) that holds a pipe to the builder; EOF (the builder was killed) makes it SIGTERM the tool's process group, SIGKILL after 10 s. Not covered: a tool that starts its own session, or the supervisor being SIGKILLed. `FO2_NO_SUPERVISOR=1` disables it. Windows relies on the Job Object. The lift key changed with this, so a cached lift is redone once.

### The launcher assets (round 5)

Every player release `vX.Y.Z` has exactly two files, `FlatOut2Recomp-Launcher-x86_64.exe` (Windows) and
`FlatOut2Recomp-Launcher-x86_64.AppImage` (Linux); the release notes point only to them and carry their hashes. The kits,
manifests, LICENSES and the FFmpeg source are in the commit's `kit-<commit>` release (the launcher downloads the kit; the
FFmpeg source is there for the LGPL). The draft job needs both launcher files, and `release_check.sh` checks the sets.

- The Windows exe is **unsigned**: SmartScreen will warn ("Windows protected your PC"; More info, Run anyway). It is one
  statically linked file (`crt-static`); CI checks its direct imports against a list of Windows system DLLs, `--version` and
  `--self-check`.
- The AppImage needs FUSE 2 or 3 to start by double click. Without FUSE:
  `./FlatOut2Recomp-Launcher-x86_64.AppImage --appimage-extract-and-run`. It needs the system `python3` with `capstone` and
  `pefile` (and clang) to build the game; `--self-check` says what is missing.
- `tools/release/launcher_pins.txt` pins appimagetool and the type-2 runtime with SHA-256 values (a mismatch fails the job).
  To update a pin: download the files into an empty directory, read them, compute the hashes, edit the file.
- The runtime's notices (including libfuse under LGPL-2.1, with the source and replacement statement) are part of `--licenses`.
- Earlier releases (`v0.1.0`, the `nightly-*` releases and `kit-305295d4d305…`, layout 1) are to be removed by the user; the
  launcher reads layout 2 only and has no compatibility with them.

## Manifest and publication

UTF-8 JSON with `kit_version` (integer format version, currently `1`),
`git_commit` (full commit ID), `platform` (`linux-x64` or `win-x64`),
`dry_run` (boolean) and `files` (object mapping each regular payload path
to its lowercase hex SHA-256). Paths are root-relative with `/` separators.
`manifest.json` does not hash itself. The external per-platform manifest
is byte-for-byte identical; `SHA256SUMS` also covers the complete archives.

The archives, manifests, licence notices and the exact FFmpeg source tarball
with both platforms' configure settings are assets of the kit release. Once
published a release is left unchanged.

The Portmaster Vorbis lookup header is byte-identical to
[`lib/lookup_data.h` in libvorbis 1.2.0](https://github.com/xiph/vorbis/blob/v1.2.0/lib/lookup_data.h).
The notices include that tag's `COPYING` alongside the header's attribution.

## Open licence questions

Publication status: cleared

The workflow builds the kit artifacts for review. Change the status to
`Publication status: cleared` only after closing the questions below.

- `tools/recomp/lift-patches.txt` credits Chloe's FlatOut2AILimitAdjuster
  (MPL-2.0) for its address map. Addresses independently checked against the
  game are facts, but checking them does not establish that the patch file
  contains no copied MPL-covered expression. Confirm provenance before
  shipping; if it is a covered file, preserve MPL notices and offer that
  file's corresponding source under MPL-2.0. The kit includes the patch
  input as editable text.
- Audit the bundled binary dependency notices, including transitive Rust
  crates in bfstool, DXVK's nested submodules and the exact llvm-mingw
  component notices. `LICENSES.txt` includes the notices found in their
  distributions and the resolved Rust dependency versions.
- Confirm that the DejaVu licence accompanying Ubuntu's `fonts-dejavu-core`
  covers the virtual keyboard atlas included by the Portmaster source.

Owner's answers (2026-12-21):

- Provenance of `lift-patches.txt`: unknown to the owner. The file's own header says the address map follows the
  FlatOut2AILimitAdjuster (MPL-2.0) and that every site was checked against this exe; some sites were found here. Still
  open: either the file is treated as MPL-covered (keep its notices, offer it under MPL-2.0), or the map is re-derived from
  the exe alone.
- Bundled binary dependency notices: accepted as `LICENSES.txt` has them.
- DejaVu: the atlas (`runtime/d3d9_gles/vkbd_font.h`) is not Android-only. `as2_imports.inc` includes it for the
  game's text drawing on the PC build too, so it ships in the kit and the notice stays.
- Decision (owner, 2026-12-21): treat `lift-patches.txt` as MPL-covered. Still to do before publication: keep the file
  under MPL-2.0 with its notice in the kit and the repository, and name where its source is offered.
- Decision: the DejaVu notice stays in the kit (confirmed by the owner).
