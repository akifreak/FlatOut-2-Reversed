# FlatOut 2 Recomp

![A race with 24 cars at 3840x2160, HD textures and the performance overlay](docs/images/race.jpg)

FlatOut 2 (2006) as a **native 64-bit program for Linux and Windows**. The game's x86 code is lifted to C by static
recompilation, compiled for x86-64 and run on a runtime that provides the Win32 and DirectX 9 calls the game makes.
Rendering is DirectX 9 on Vulkan through [DXVK](https://github.com/doitsujin/dxvk). The long-term goal is a modern
rebuild of the game, grown from readable source code (see [Goals](#goals)).

The repository holds no game files and no code lifted from them. You need your own copy of the game; the lift and
everything derived from it are built on your machine into `build/`.

> Work in progress. It boots and plays menus and races, mostly tested on Linux. See [Status](#status).

## Download

Get the launcher from the [Releases page](../../releases): `FlatOut2Recomp-Launcher-x86_64.exe` (Windows, unsigned: SmartScreen
will warn) or `FlatOut2Recomp-Launcher-x86_64.AppImage` (Linux). Pick your own FlatOut 2 folder and the launcher downloads the
game-free kit and builds the game on your PC. Linux needs `python3` with `capstone` and `pefile` and `clang`. Nothing from the
game is ever uploaded. See [docs/launcher.md](docs/launcher.md) and [docs/release.md](docs/release.md).

## What it is built on

| Project | Role |
|---|---|
| [badcats72/flatout2-portmaster](https://github.com/badcats72/flatout2-portmaster) (MIT) | The ARM64 handheld port this project starts from: its runtime and its lift configuration |
| [sp00nznet/pcrecomp](https://github.com/sp00nznet/pcrecomp) (MIT) | The x86 → C lifter |
| [doitsujin/dxvk](https://github.com/doitsujin/dxvk) | Direct3D 9 on Vulkan, with two small patches (BC7 textures, alpha to coverage) |
| [ZackWilde27/FlatOut-2-decomp](https://github.com/ZackWilde27/FlatOut-2-decomp) | A Ghidra database whose function names go into the lifted C (nothing from it is stored here) |
| [ocornut/imgui](https://github.com/ocornut/imgui) (MIT) | Dear ImGui and its Direct3D 9 renderer for the performance overlay |
| [xNyaDev/bfstool](https://github.com/xNyaDev/bfstool) (MIT or Apache-2.0) | Reads and writes the game's `.bfs` archives; vendored in `tools/bfstool` with write support added, see its `VENDORED.md` |

The first five are git submodules in `external/`. They stay untouched: this repository keeps its
changes as patches in [tools/recomp/patches/](tools/recomp/patches/) (runtime), [tools/recomp/patches/pcrecomp/](tools/recomp/patches/pcrecomp/)
(lifter) and [tools/recomp/dxvk-patches/](tools/recomp/dxvk-patches/) (DXVK) and applies them to a copy under `build/`.

## Status

- **Linux x86-64** and **Windows x64** (cross-built on Linux or built on Windows in Git Bash): intro videos, menus
  and races on Vulkan 1.3. Windows is tested to the menu on Windows 11 and in a race under Wine.
- **Desktop use**: 16:9 to 32:9 widescreen with the HUD at the screen edges, pads without setup with Xbox and
  PlayStation button icons, performance overlay (F3), screenshots (F12).
- **Settings in the game's own options menu**: resolution, fullscreen, antialiasing up to 8x, HD textures, texture
  quality, view distance.
- **Up to 24 cars in a race** (you and 23 AI) and up to 24 players in a **LAN** game, with this build on every machine.
- **HD texture pack** (optional): the game's textures upscaled 4x with an AI model and swapped in at run time, with 16x
  anisotropic filtering. You make it from your own game files with [tools/recomp/upscale/](tools/recomp/upscale/)
  (PyTorch and a GPU; about 21 GB at 4K).
- **Readable source**: 143 game functions (3D math, rigid-body physics, the world's bodies, joint solver, ray box test, wheel, tire forces, car model nodes, player motion, camera paths)
  written in C11 under [src/](src/README.md). Each gives bit for bit the result of the lifted function, checked by
  [tests/math/check.py](tests/math/check.py), and all 143 run in the game in place of their lifted twins.

Fullscreen preserves the selected aspect ratio with black bars when needed. Still open are frame pacing on more
setups, more hand testing of pad and audio, and a full session on Windows. Display mode and antialiasing apply after a restart.

## Goals

A goal is checked when it is done and tested in the game.

**Platform**

- [x] **Native 64-bit on Linux and Windows**, rendering on Vulkan.
- [x] **Display settings in the game's options menu** (resolution, fullscreen, antialiasing, HD textures) instead of
  a setup dialog before the start.
- [x] **More detail than the original allows**: antialiasing up to 8x, sharper car reflections, twice the view
  distance, tyres, cones and other loose objects drawn from further away.
- [x] **Dear ImGui performance overlay** and **screenshots** (F12). F3 or Select + R3 cycles through off,
  a compact FPS counter and the full panel with frame time and GPU time graphs, estimated GPU load and 1% lows.

**Multiplayer and input**

- [x] **Up to 24 cars in a race** and up to 24 players in a LAN game.
- [x] **Pads without setup**: a connected pad drives right away, with Xbox or PlayStation button icons in the menus.
- [ ] **Join a LAN game by IP address**: an address field in the join menu (with the port, and the last addresses
  remembered), so a game can be joined across subnets, over a VPN or when the broadcast search finds nothing.
  Hosting shows the address and port to give the others.
- [ ] **Pads that work, with full mapping**: every pad SDL3 knows works without setup (Xbox, PlayStation, Switch,
  8BitDo and generic DirectInput pads), pads plugged in while the game runs are picked up, and with several pads
  connected the game uses the one a button is pressed on. Every action can be put on any button or axis in the
  options menu, with a picture of the pad that shows what each button does. Saved per pad type, with a reset to
  the defaults. Any menu screen can be used with the pad alone, so no pad gets stuck behind the UI.
- [ ] **Keyboard mapping**: every action can be put on any key, in the options menu, as a list. Saved, with a
  reset to the defaults.
- [ ] **Glance with the right stick**: free look around the car while driving, for a quick look at who is
  behind you; the camera springs back when the stick is let go.

**Sound, video and screen**

- [x] **Widescreen from 16:9 to 32:9**, with the race HUD at the screen edges and the intro videos in 16:9.
- [x] **HD texture pack**: the game's textures upscaled 4x with an AI model, with 16x anisotropic filtering.
- [ ] **Your own music**: a music menu with a list of sources that can each be enabled or disabled. The game's own
  tracks are one source that can be disabled but not removed; folders of your own audio files can be added and
  removed as further sources.
- [ ] **Upscaled videos**: the intro and menu videos upscaled like the textures, made from your own game files
  with a tool in [tools/recomp/](tools/recomp/) and played in place of the originals when present.
- [ ] **Menus for any screen shape**: the menus and HUD laid out for 16:9 to 32:9 and for any resolution, not
  stretched or boxed from 4:3. Possibly a new UI written from scratch that adapts to the screen.
- [ ] **A new renderer** on native Vulkan with DLSS, XeSS and FSR upscaling and HDR output. See
  [docs/plan.md](docs/plan.md).
- [ ] **Physics independent of the frame rate**, so high refresh rates run smoothly.

**For development**

- [x] **Function names** from the Ghidra database in the lifted C.
- [x] **Tests in CI** on Linux and Windows for the readable source; the bit-exact comparison with the lift runs
  locally.
- [ ] **The game as readable source**: functions named and understood, rewritten in C11 one subsystem at a time,
  each rewrite replacing its lifted twin while the game plays the same. Progress, updated by
  [tools/recomp/progress.py](tools/recomp/progress.py):

<!-- progress:begin -->
| | Progress | Done |
|---|---|---|
| Readable C, by code size | `█░░░░░░░░░░░░░░░░░░░░░░░░░░░░░` | 3.8 % (80 of 2,091 KB) |
| Readable C, by function | `█░░░░░░░░░░░░░░░░░░░░░░░░░░░░░` | 1.8 % (143 of 7,818) |
| Named (Ghidra database) | `████████░░░░░░░░░░░░░░░░░░░░░░` | 28.3 % (2,213 of 7,818) |
<!-- progress:end -->

- [ ] **CMake as the only build system** for Linux and Windows. It compiles and links the complete executable;
  the scripts still prepare the lift, dependencies and runtime files.
- [ ] **Tests for every rewritten subsystem**, bit for bit against the lift.

## Building

You need the `FlatOut2.exe` of version 2.1.0.9 (the Zoom Platform release; the Steam version was updated to match it in
2024), MD5 `1f8cae2b47276ca134750ba438aa35ca`, and `d3dx9_30.dll` from the same folder. The GOG exe has the same `.text`
but is not what the lift is checked against. Put the game in `assets/FlatOut2/` (the default of the scripts) or pass its
folder.

```sh
git clone --recurse-submodules https://github.com/akifreak/FlatOut-2-Reversed.git FlatOut2Recomp
cd FlatOut2Recomp
```

Existing clones can fetch Dear ImGui with `git submodule update --init external/imgui`.

Linux needs `clang`, `python3`, the SDL3 development package (pkg-config), `glslang`, Vulkan 1.3 drivers and `cargo`
(for the `.bfs` archive tool). Ghidra is optional and only adds function names (`GHIDRA_INSTALL_DIR`, default
`/opt/ghidra`). Create the Python environment once (the DXVK build takes `meson` and `ninja` from it):

```sh
python3 -m venv .venv && .venv/bin/pip install capstone pefile meson ninja
```

Then, with `GAME` pointing at the folder that holds the game's files:

```sh
tools/recomp/lift.sh "$GAME"              # exe and d3dx9_30.dll to C, in build/gen (long, resumable)
FO2_GAME_DIR="$GAME" tools/recomp/build.sh    # DXVK, a VP3-only FFmpeg, the runtime, the link -> build/fo2.x86_64
tools/recomp/run.sh "$GAME"               # runs it in build/run/; the game folder is never written
```

`run.sh` and `smoke.sh` also accept `FO2_GAME_DIR` when no game directory is passed. Set `FO2_RUN_DIR` on
`run.sh` to keep a separate working directory and Savegame for another installation.

The Windows build is `tools/recomp/build-win64.sh` (cross-build with [llvm-mingw](https://github.com/mstorsjo/llvm-mingw)
on Linux, `MINGW` points at it) and produces `build/win64/FlatOut2/`. On Windows itself, run
`tools/recomp/win64/setup-windows-host.sh` once in Git Bash to fetch the toolchain. `tools/recomp/run-win.ps1` runs the
result and `tools/recomp/package-win.ps1` packs it into a zip.

Both scripts support incremental builds with CMake 3.21 or newer and Ninja. Choose a mode with `FO2_CMAKE`.

| Mode | Generated C | Runtime, adapters, readable source and link |
|---|---|---|
| unset or `0` | Shell | Shell |
| `1` | Existing shell object cache | CMake |
| `full` | CMake | CMake |

```sh
FO2_CMAKE=full tools/recomp/build.sh
FO2_CMAKE=full tools/recomp/build-win64.sh
```

The first `full` build compiles all generated files in a separate cache. Keep the same mode for subsequent builds.
Ninja tracks the included headers and compiler flags and skips the link if nothing changed. To try the host build
with an existing shell-built guest, use `FO2_CMAKE=1 tools/recomp/build.sh host` or its Windows equivalent.

On Linux, smoke-test a built program with Gamescope and a Vulkan driver. The Windows test also requires Wine.
Each run starts with an empty Savegame in its own directory and uses dummy audio. It checks the switch from
fullscreen to a window and back on a 16:10 display, then requests a normal quit after 420 frames and checks
for a clean shutdown with no pending writers. Logs stay in `build/smoke-*/`.

```sh
tools/recomp/smoke.sh linux "$GAME"
tools/recomp/smoke.sh win64 "$GAME"
```

The readable source, guest adapters and tests build with CMake 3.21 or newer and GCC or Clang. They need no
game files or submodules. The link test checks that every [registered adapter](tools/recomp/readable_targets.sh)
resolves against the C library and a minimal stand-in for the runtime. It does not execute guest code.
[GitHub Actions](.github/workflows/readable.yml) runs them on Linux and Windows for pushes and pull
requests. Python 3 enables the additional test for the replacement cache.

```sh
cmake --preset default && cmake --build --preset default && ctest --preset default
cmake --preset sanitize && cmake --build --preset sanitize && ctest --preset sanitize   # with ASan and UBSan
```

On Linux the `win64` preset cross-compiles the same tests with llvm-mingw (set `MINGW` to its installation
directory if needed). Only the test run requires Wine. The cache and build script tests run on the Linux host.

```sh
cmake --preset win64 && cmake --build --preset win64 && ctest --preset win64
```

After running `lift.sh` on Linux, use the optional `lift` preset to compare the CMake-built functions and adapters
with the local lift, bit for bit. It requires Python 3.9 or newer and the flatout2-portmaster submodule.
The generated reference stays under `build/cmake/lift/`.

```sh
cmake --preset lift && cmake --build --preset lift && ctest --preset lift
```

The standalone `python3 tests/math/check.py --lift` runs the same comparison with a fresh build in a temporary directory.

## Repository layout

| Path | What |
|---|---|
| [src/](src/README.md) | The readable C11 source of 143 game functions |
| [tests/math/](tests/math) | Tests for it, with a bit-exact comparison against the lift |
| [CMakeLists.txt](CMakeLists.txt) | CMake build of `src/`, the guest adapters, the runtime and tests |
| [tools/recomp/](tools/recomp) | Lift, build and run scripts, the patches, hooks and lift patches, the DXVK additions, the texture-pack tools |
| [tools/bfstool/](tools/bfstool/VENDORED.md) | `.bfs` archive tool with write support |
| [external/](external) | The submodules listed above |
| [docs/](docs) | [recomp-build.md](docs/recomp-build.md): the build log, one section per change. [plan.md](docs/plan.md): decisions and the road ahead. [skeleton.md](docs/skeleton.md), [bfs-and-scripts.md](docs/bfs-and-scripts.md), [player-count.md](docs/player-count.md): notes on the game itself |

## Credits and notices

This is an unofficial fan project. FlatOut is a trademark of its owners; the game and its data are not part of this
repository and are not distributed with it.

Thanks to badcats72 and the NFSU2 port ([manuelpllull/nfsu2-recompiled-r36s](https://github.com/manuelpllull/nfsu2-recompiled-r36s))
for the runtime this is built on, to sp00nz for pcrecomp, to ZackWilde27 for the Ghidra database, to xNyaDev for bfstool,
and to Chloe's [FlatOut2AILimitAdjuster](https://github.com/gaycoderprincess/FlatOut2AILimitAdjuster) (MPL-2.0), whose
address map of the game's fixed-size player tables guided the player-count patch. The pad icons are CC0 from
[Xelu's prompts](https://thoseawesomeguys.com/prompts/) (see [tools/recomp/data/pad_icons_src/](tools/recomp/data/pad_icons_src/LICENSE.txt)).

## License

MIT, see [LICENSE](LICENSE). The submodules and the vendored bfstool keep their own licenses.
