# FlatOut 2 Recomp

FlatOut 2 (2006) as a **native 64-bit program for Linux and Windows**, built by static recompilation: the game's x86 code
is lifted to C, compiled for x86-64 and run on a runtime that implements the Win32 and DirectX 9 calls the game makes.
No emulator, no 32-bit process. Rendering is DirectX 9 on Vulkan through [DXVK](https://github.com/doitsujin/dxvk).

This repository holds **no game files and no code lifted from them**. You need your own copy of the game. The lift and
everything derived from it are built on your machine and land in `build/`.

> Work in progress, built and tested by one person. It boots, plays menus and races, and has been tried mostly on
> Linux. See [Status](#status) for what is known to work and what is not.

## What it is built on

| Project | Role |
|---|---|
| [badcats72/flatout2-portmaster](https://github.com/badcats72/flatout2-portmaster) (MIT) | The ARM64 handheld port this project starts from: its runtime and its lift configuration |
| [sp00nznet/pcrecomp](https://github.com/sp00nznet/pcrecomp) (MIT) | The x86 → C lifter |
| [doitsujin/dxvk](https://github.com/doitsujin/dxvk) | Direct3D 9 on Vulkan, with two small patches (BC7 textures, alpha to coverage) |
| [ZackWilde27/FlatOut-2-decomp](https://github.com/ZackWilde27/FlatOut-2-decomp) | A Ghidra database whose function names go into the lifted C (nothing from it is stored here) |
| [xNyaDev/bfstool](https://github.com/xNyaDev/bfstool) (MIT or Apache-2.0) | Reads and writes the game's `.bfs` archives; vendored in `tools/bfstool` with write support added, see its `VENDORED.md` |

The first four are git submodules in `external/`. They stay untouched: this repository keeps its
changes as patches in [tools/recomp/patches/](tools/recomp/patches/) (runtime), [tools/recomp/patches/pcrecomp/](tools/recomp/patches/pcrecomp/)
(lifter) and [tools/recomp/dxvk-patches/](tools/recomp/dxvk-patches/) (DXVK) and applies them to a copy under `build/`.

## Status

What works:

- **Linux x86-64**: intro videos, menus, races, DXVK on Vulkan 1.3.
- **Windows x64**: cross-built on Linux (llvm-mingw) or built on Windows in Git Bash. Boots to the menu on Windows 11 and
  plays a race under Wine. A hand test of a full session on Windows is still open.
- **Double-precision physics**, as the original computes it (the x87 stack is kept in `double`). The single-precision
  step some ports apply is deliberately not applied.
- **Desktop use**: SDL3 window and input, 16:9 to 32:9 widescreen with the HUD at the screen edges, 16:9 intro videos,
  analog pad driving, button icons for Xbox and PlayStation pads, rumble, a performance overlay (F3), screenshots (F12).
- **Settings in the game's own options menu**: resolution, fullscreen, antialiasing up to 8x, HD textures, texture
  quality, view distance. No launcher.
- **Up to 24 cars in a race** (you and 23 AI) and up to 24 players in a **LAN** game. Everyone needs this build; the
  original game cannot join such a session. GameSpy is gone (its servers are).
- **HD texture pack** at run time (optional): the game's textures upscaled 4x with an AI model and swapped in at draw
  time, with 16x anisotropic filtering. The pack is not distributed: [tools/recomp/upscale/](tools/recomp/upscale/)
  makes it from your own game files and needs PyTorch and a GPU. At 4K it is about 21 GB.
- **Readable source**: 74 game functions (3D math, rigid-body physics, the joint solver, the wheel) written by hand in
  C11 under [src/](src/README.md). Each returns bit for bit what the lifted function returns, checked by
  [tests/math/check.py](tests/math/check.py), and all 74 run in the game in place of their lifted twins.

Open:

- Fullscreen on screens that are not 16:9 is stretched (a letterboxed mode is planned).
- Frame pacing is an immediate present plus the runtime's own limiter; not yet judged on many setups.
- Pad and audio need more hand testing.
- Display mode and antialiasing take effect after a restart.

## Goals

1. **A modern rebuild of FlatOut 2** from the readable source, one subsystem at a time. Not the whole game in one go:
   a subsystem is done when the lifted functions it replaces are gone and the game plays the same. 2,213 of the game's
   7,818 functions have a name so far; the rest of the lift is one line of C per x86 instruction.
2. **A renderer for the rebuild**: native Vulkan only, with DLSS, XeSS and FSR upscaling and HDR output. No frame
   generation, no DirectX 12. This needs data the original renderer never produces (motion vectors, camera cuts,
   a separate UI pass, what glows), which has to be recovered from the game code first. Details in
   [docs/plan.md](docs/plan.md).
3. **Physics tick independent of the frame rate**, so high refresh rates work without touching the simulation.

## Building

You need the `FlatOut2.exe` of version 2.1.0.9 (the Zoom Platform release; the Steam version was updated to match it in
2024), MD5 `1f8cae2b47276ca134750ba438aa35ca`, and `d3dx9_30.dll` from the same folder. The GOG exe has the same `.text`
but is not what the lift is checked against. Put the game in `assets/FlatOut2/` (the default of the scripts) or pass its
folder.

```sh
git clone --recurse-submodules <this repository>
cd FlatOut2Recomp
```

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

The Windows build is `tools/recomp/build-win64.sh` (cross-build with [llvm-mingw](https://github.com/mstorsjo/llvm-mingw)
on Linux, `MINGW` points at it) and produces `build/win64/FlatOut2/`. On Windows itself, run
`tools/recomp/win64/setup-windows-host.sh` once in Git Bash to fetch the toolchain. `tools/recomp/run-win.ps1` runs the
result and `tools/recomp/package-win.ps1` packs it into a zip.

The tests of the readable source need only Python 3 and a C compiler; `--lift` also needs the lift:

```sh
python3 tests/math/check.py
python3 tests/math/check.py --lift
```

## Repository layout

| Path | What |
|---|---|
| [src/](src/README.md) | The readable C11 source of 74 game functions (documented in German) |
| [tests/math/](tests/math) | Tests for it, with a bit-exact comparison against the lift |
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
