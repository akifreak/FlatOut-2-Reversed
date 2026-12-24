# Native build — static recompilation for Windows x64

Goal: **FlatOut 2 as a native 64-bit Windows executable** (Windows 10/11, no emulator), built from the game's
own x86 code by static recompilation. Native x86-64 Linux comes first as a stepping stone: same lift, same
runtime, easier to debug.

Started 2026-12-05. Status at the end of this file. What comes next (DXVK, SDL3, ...): `plan.md`.

## The base: the ARM64 handheld port

[`badcats72/flatout2-portmaster`](https://github.com/badcats72/flatout2-portmaster) (MIT, submodule
`external/flatout2-portmaster`) recompiles FlatOut 2 to ARM64 Linux for handhelds and runs at 25–39 FPS
there. It lifts `FlatOut2.exe` and `d3dx9_30.dll` to C with [pcrecomp](https://github.com/sp00nznet/pcrecomp)
(submodule `external/pcrecomp`) and links the C against a runtime of its own. That runtime comes from the
NFSU2 port ([`manuelpllull/nfsu2-recompiled-r36s`](https://github.com/manuelpllull/nfsu2-recompiled-r36s), MIT):
- a Win32 for the guest, **implemented, not forwarded**: kernel, files, threads, MSVCRT, DirectSound,
  DirectInput, WinSock
- D3D9 → OpenGL ES through MojoShader
- SDL3 for window, audio and pads (SDL2 in the upstream runtime; ported by patch 0005)

The fork `deivid22srk/flatout2-portmaster` only adds an unfinished Android app. It is not used.

**The exe.** Upstream needs the GOG/Zoom v2.1.0.9 `FlatOut2.exe`, MD5 `1f8cae2b47276ca134750ba438aa35ca`:
here that is `assets/FlatOut2/FlatOut2.exe`, a Zoom-layout install (`data.bfs`,
`langpack.bfs`, `fo2_zoom.dll`). The GOG exe in `assets/FlatOut 2 GoG/` (MD5 `40078c…`) has a byte-identical
`.text` (see `skeleton.md`), but the lift is tied to the Zoom one.

Why this route and not pcrecomp's own Windows host: `native32` forwards guest calls to the real Win32. That
only works in a 32-bit process, because the guest's pointers and structures are 32-bit. In a 64-bit process
the guest has to live in a 4 GiB window and see an implemented Win32, which is what the upstream runtime does.

## What upstream does not ship

Upstream's repository cannot be built as published. Four gaps, each found by a failure here:

1. **The extended `recomp_types.h` / `recomp_simd.h` are missing.** Upstream's `.gitignore` pattern
   `recomp_*.h`, meant for lifted output, also drops these headers. The runtime needs
   `RecompCpu` / `RECOMP_TLS_STRUCT`, the x87 window and `V128`, and pcrecomp's header has none of them.
   Fix: taken from the NFSU2 port into `tools/recomp/include/` (provenance in its README). Upstream's
   `sdk/include/recomp32/*.orig-nfsu2` files are byte-identical to NFSU2's, so it is the same lineage.
   How upstream built anyway: `arm64_guest.h` is force-included first and finds a local, ignored copy;
   its include guard then keeps pcrecomp's copy out.
2. **The lifter is a patched pcrecomp that was never published.** pcrecomp HEAD fails with
   `Lifter.__init__() got an unexpected keyword argument 'hook_sites'`. Fix: pin `external/pcrecomp`
   to `35548b8`, the NFSU2 port's pin, and apply `tools/recomp/patches/pcrecomp/`:
   - 0001–0014: the NFSU2 patches (`RECOMP_HOOK`, x87 window, `RECOMP_STRICT_ICALL`, the SSE emitter,
     `RECOMP_MEM_QUAL`, …). They no longer apply to pcrecomp HEAD.
   - 0015: `fcmovcc`, backported from pcrecomp #215 (2026-11-28, after FlatOut 2 v1.0).
   - 0016 (ours): `fcomi` / `fucomi` were unimplemented and `fcomip` compared with st(1) whatever its
     operand. `NOTES.md` §5 names exactly this fix for the collision code at `0x562DA0`.
   - 0017 (ours): `fcom`, `fcompp` and `ftst` wrote their result into the lazy EFLAGS, which only the
     `fcomi` family does. A jcc right after `fnstsw ax` then tested the x87 compare instead of the integer
     flags from before it: 23 branches in FlatOut 2 (section "Readable source in the game").
   - 0018 (ours): an unordered compare (a NaN) after `fcomi`, or `sahf` after `fcom`, sets ZF = PF = CF = 1,
     so `jb`, `jbe` and `je` are taken and `jae`, `ja` and `jne` are not. The lifter's inline conditions
     for the x87 flag state counted it as "greater". `fcmovcc` uses the same conditions, which changed 42
     `fcmov` sites in the exe (the collision code at `0x562DA0` and others between `0x562000` and
     `0x59D000`): a NaN became the minimum of a triangle's extent where the CPU keeps the other value.
     The runtime's `recomp_cond` already had it right. `lift.sh` now lifts both modules again when the
     patched lifter is rebuilt; before, a changed patch rebuilt the lifter but kept the old lift, and
     the d3dx9 lift still predated 0017 (11 `je`/`jne` after `fcom`, 5,404 lines fewer after it).
3. **`catalog.ps1` never runs `reloc_seeds.py`**, though `NOTES.md` §5 counts on its seeds. `lift.sh` runs it.
4. **`catalog_module.ps1` never runs `reachable_filter.py`.** The unfiltered d3dx9_30.dll lift is
   17,406 functions with 313,547 unimplemented sites: `.rdata` merged into `.text`, decoded as code.
   `NOTES.md` says that gives ~5 GB of C that Clang refuses. `lift.sh` filters to what the exe can reach.

The lift matches upstream's numbers (2026-12-06):

| | here | upstream (`NOTES.md`) |
|---|---|---|
| FlatOut2.exe | 16,469 functions, 0 failures, 194 unimplemented sites (all data) | 16,430 / 193 |
| d3dx9_30.dll after the filter | 4,872 of 17,876 functions, 0 failures, 2,463 unimplemented | 4,872 / 2,463 (exact) |
| local x87 window | 4,830 of 5,041 x87 functions, 7,422 call sites annotated | 4,841 / 7,496 |

Lifted C: 59 files, 320 MB, no function in single precision.

## Precision: double throughout

Upstream's `lw.ps1` ends with `x87float.py`, which turns the physics range `0x562000`–`0x575000`
(`config/x87_float.txt`) to single precision, for speed on Cortex-A35/A53. **We do not run it.** The lift
keeps the x87 stack in `double` (53-bit mantissa) everywhere. Sources an earlier run turned to float are
detected and lifted again.

Worth knowing: double is *more* precise than the original game ran, not equal to it.
- FlatOut 2 creates its device (`IDirect3D9::CreateDevice` at `0x5A6B95`, interface pointer at `0x8DA784`)
  with BehaviorFlags `0x20`, `0x40` or `0x50` (software, hardware, hardware+pure vertex processing), computed
  at `0x5A6B4C`–`0x5A6B70`. **`D3DCREATE_FPU_PRESERVE` (`0x2`) is never set.**
- Without that flag, Direct3D 9 sets the calling thread's x87 control word to 24-bit precision.
- So on Windows the original computes x87 intermediates at single precision on that thread. That is
  probably the game thread, which also steps the physics.
- Not yet checked: whether the game loads its own control word afterwards (`fldcw` / `_controlfp` with
  precision bits), and which thread runs the physics.
- The lift ignores the x87 precision control in any case: all x87 arithmetic is `double`.

Bit-exact physics would mean emulating the 24-bit precision control, which neither double nor float does
exactly.

## Pipeline

```
tools/recomp/lift.sh     # exe + DLL -> C          (Rust fo2lift by default, about 40 s; FO2_LIFTER=python: Python, pcrecomp, about 40 min cold, up to 25 GB RAM)
tools/recomp/build.sh    # C -> build/fo2.x86_64   (clang, native Linux x86-64; guest ~10 min at 12 jobs)
tools/recomp/run.sh      # play it from build/run/ (log: build/run/log.txt)
                         # build-win64.sh          (planned: llvm-mingw -> Windows x64 .exe)
```

`run.sh` builds `build/run/gamedata/` from **hard links** to the game files, plus a real local `Savegame/`.
The install under `assets/` is never written. Symlinks do not work: the runtime refuses a symlink that leaves
its data root and stops with `Guest symlink leaves data root`. `run.sh` also writes the render size
(`FO2_RENDER`, default 1280x720) into `device.cfg`, as upstream's launcher does, so the game's
auto-configuration does not rerun at every boot.

Setup: `.venv` with `capstone` and `pefile`. Everything under `build/` is derived from the game binary and
gitignored.

| Path | What |
|---|---|
| `build/pcrecomp/` | worktree of `external/pcrecomp` at the pin with the lifter patches (rebuilt when a patch changes) |
| `build/lift/`, `build/lift_d3dx/` | seeds and catalogs; the DLL relocated to `0x00A00000` (`d3dx9_30.orig.dll` is the original) |
| `build/gen/` | the lifted C (`recomp_*.c`, `d3dx_recomp_*.c`), `nfs_lw.h` |
| `build/include/` | `fo2_exe_profile.h`, `fo2_text_tables.h` regenerated for this lift (shadow upstream's copies) |
| `build/src/` | patched copy of upstream's `runtime/` and `third_party/` (`tools/recomp/patches/*.patch`); the submodule stays clean |

Each step leaves a `.done` stamp. Delete it to redo that step.

### Host portability

**Linux x86-64.** The runtime is nearly portable. `tools/recomp/patches/0001-x86_64-host.patch` adds two
missing includes (`<cmath>`, `<climits>`) and x86-64 register reads in the crash handler and the profiler,
which read aarch64 `mcontext` fields, and limits upstream's core pinning (cores 1-3, for the RK3326) to
aarch64. The link uses the system SDL2 and Mesa's GLES/EGL. The rendering path
stays upstream's (`NFS_R36S` + `NFS_GLES`).

`0002-ffmpeg-8-and-newer.patch`: upstream looks for FFmpeg `libavcodec.so.58`–`.61` only, and this system has
`.63`. The struct heads `fo2_video.c` reads by fixed layout were checked with `offsetof` against the
avcodec 63 / avutil 61 headers: identical (`AVCodecContext.codec_tag` 28; `AVPacket` buf/pts/dts/data/size
0/8/16/24/32; `AVFrame` data 0, linesize 64, width 104, height 108, format 116). So `.63`/`.61` and
`.62`/`.60` are added.

**First boot, 2026-12-06 (Linux x86-64, Mesa, 4K screen, 8BitDo pad).**
- Guest: all 59 lifted files compile with no error against the NFSU2 header.
- Boot: the exe is recognised (`fo2-zoom matches the lifted code`, 0 differing pages), 239 imports bound,
  16,469 lifted functions. Every runtime self-test passes: heaps, scheduler with x87/XMM/TLS state,
  DirectInput, DirectSound, critical sections, generated callbacks.
- d3dx9_30.dll mapped at `0xA00000`, its DllMain runs, the archives open, `BDX9 Render Window` 1280x720,
  `CreateDevice`.
- Videos play through FFmpeg 63 (boot movies 1024x576, menu 320x240).
- It then renders a 3D scene (likely the attract demo): ~1,200 draws a frame at the 100 FPS cap, game
  thread 0.77 ms a frame. 8 shader programs fail to link: upstream's known bloom case (`FO2_FIX_VARYINGS`),
  off by default.
- No crash in 45 s unattended. Not yet played by hand.

**Windows x64.** Toolchain: llvm-mingw 23.1 (clang + lld, UCRT, winpthreads) in `/opt/llvm-mingw`,
cross-compiled from Linux by `tools/recomp/build-win64.sh`. MinGW already provides pthread (winpthreads
honours the 64 MiB guest-thread stacks), `opendir`, `clock_gettime`. Upstream's code changes little: the POSIX
parts run on shims in `tools/recomp/win64/`:

| Area | Linux | Windows |
|---|---|---|
| guest memory, 4 GiB fixed at `0x1000000000` (`guest_memory.h`) | `mmap` / `mprotect` | `compat/sys/mman.h` on `VirtualAlloc` / `VirtualProtect` |
| network (`guest_network.inc`, `fo2_imports.inc`) | BSD sockets, `ioctl`, `getifaddrs` | `compat/fo2_net.h` + `win64_compat.c`: sockets get int descriptors from `0x40000000` up, mapped to Winsock `SOCKET`s; `errno` from `WSAGetLastError`; `poll` on `WSAPoll`; `getifaddrs` and `SIOCGIFHWADDR` on `GetAdaptersAddresses` |
| files (`guest_files.inc`) | `pread` / `pwrite` | `ReadFile` / `WriteFile` with an `OVERLAPPED` offset (data.bfs is 2.47 GB: `_FILE_OFFSET_BITS=64`); binary `fmode`; `wchar_t` overloads for `std::filesystem::path::c_str()` |
| crash handler | `sigaction`, `ucontext` | vectored exception handler (patch 0003) |
| profiler, hang dump, `/proc` readers | `SIGPROF`, `backtrace`, `getrusage` | left out (patch 0003); the `/proc` reads fail quietly |
| FMV through FFmpeg | `dlopen` `libavcodec.so.N` | `compat/dlfcn.h`: `LoadLibrary`, `libavcodec.so.62` -> `avcodec-62.dll` |
| GL | linked against `libGLESv2` | `win64/gen_gl_loader.py` writes a thunk per GLES 2 function (gl2.h + gl2ext.h, 696): the first call resolves it through `SDL_GL_GetProcAddress`. Works with the driver's ES profile or ANGLE. `KHRONOS_STATIC` drops the headers' `dllimport` |
| image base | non-PIE (`0x400000`) | `--image-base=0x10000000`, no ASLR (see below) |

Findings on the way:
- **The exe must load below 4 GiB.** The indirect-call cache in `arm64_guest.h` stores host function
  addresses truncated to 32 bits (`(uint32_t)(uintptr_t)fn`). On Linux `-no-pie` keeps the exe at `0x400000`.
  MinGW's default x64 base is `0x140000000`, which would make every cached indirect call jump to a truncated
  address. Linked with `--image-base=0x10000000 --disable-dynamicbase --disable-high-entropy-va`.
- **Windows' main-thread stack is 1 MiB.** Raised to 64 MiB (`--stack`), as the runtime gives its guest
  threads.
- **LLP64:** `long` is 32-bit on Windows. Checked: neither the generated code, nor the recomp headers, nor the
  host runtime keeps a pointer or address in a `long`. The only `(unsigned long)` casts are `printf` arguments.
- **`wchar_t` is 16-bit on Windows.** The guest's wide strings are read as 16-bit units (`as2::read16`), never
  through the host `wchar_t`. No change needed.
- **TLS:** `__thread` works with llvm-mingw's native TLS. The guest's per-thread CPU struct costs three
  instructions at function entry (`gs:0x58` -> slot array -> index) instead of Linux's one `fs:`-relative load.
- The dxvk "native" headers in upstream's SDK (a `windows.h` for Linux) hide the real Win32 API. The Windows
  build uses MinGW's own `windows.h` and `d3d9.h` instead.
- Linux values for `ESHUTDOWN` / `EHOSTDOWN` collide with the UCRT's POSIX errno range: picked 200/201.
- Winsock's `struct pollfd` has a 64-bit `SOCKET` and breaks upstream's braced initialisers from an `int`:
  outside the shim, `pollfd` names a BSD layout.
- `D3DCAPS2_CANRENDERWINDOWED` is missing from MinGW's `d3d9caps.h` (retired from the SDK): defined.
- `main.cpp` pins the process to cores 1-3 under `#if defined(__linux__)` (tuning for the RK3326 handheld).
  That hit the Linux x86-64 build too; patch 0001 now limits it to aarch64. Windows was never affected.

Patch `0003-win64-host.patch` holds the source edits (all under `_WIN32`); it is regenerated from `build/src` by
`win64/regen-patch.sh`. `win64/check.sh` syntax-checks the host units. All host units compile with no error.

**First build, 2026-12-06.** All 59 guest objects compile for `x86_64-w64-mingw32` with no error (83 s on
16 threads). The link needed `-lpthread` (llvm-mingw's libc++ uses Win32 threads, so winpthreads is not
pulled in by itself). `FlatOut2.exe` is 119 MB, image base `0x10000000`, no `DYNAMIC_BASE`, 64 MiB stack;
it imports only Windows' own DLLs and the UCRT (part of Windows 10 and later). SDL2 2.32.10 (official MinGW
package, `build/deps`) is linked in statically.

**First start under Wine 11.23 (Mesa, RX 9070 XT):** the runtime comes up to window creation, then
`Failed to create SDL window: Could not initialize OpenGL / GLES library`. A small SDL test program shows
why: Wine's WGL gives a desktop OpenGL 4.6 compatibility context but has no
`WGL_EXT_create_context_es2_profile`, so SDL falls back to EGL and finds no `libEGL.dll`. Real Windows
drivers (NVIDIA, AMD, Intel) do have the extension. Fallback for the rest: ANGLE (GLES on Direct3D 11) next
to the exe. SDL picks it up by itself when the WGL ES profile is missing; `SDL_OPENGL_ES_DRIVER=1` forces it.
`build-win64.sh` takes ANGLE from MSYS2's clang64 repository (pinned packages: angleproject r25748,
libc++-runtime 23.1.6, zlib 1.4) and copies `libEGL.dll`, `libGLESv2.dll`, `libc++.dll`, `zlib1.dll` beside
the exe (`NO_ANGLE=1` leaves them out).

The end product: `build/win64/FlatOut2/` with `FlatOut2.exe` and ANGLE's four DLLs, next to the player's
own game data (a `gamedata` folder). `FO2_WINE=1 tools/recomp/run.sh` runs it under Wine in `build/run/`.

## DXVK (Vulkan) on Linux

Decision: Vulkan everywhere, GLES goes (`plan.md`). The game talks to a D3D9 COM interface, and the runtime
hands it whatever `Direct3DCreate9` returns, so DXVK's D3D9 replaces `d3d9_gles` without a renderer of our
own. Built from `external/dxvk` (v3.2) by `tools/recomp/build-dxvk.sh` (native, SDL2 window system, only
`libdxvk_d3d9` and `libdxvk_dxgi`; 12 s). `tools/recomp/build.sh` links `build/fo2.x86_64`;
`tools/recomp/run.sh` runs it.

What it took (patch `0004-dxvk-renderer-and-fixes.patch`, `tools/recomp/dxvk/dxvk_host.cpp`):
- The build keeps upstream's R36S configuration (render thread, call shortcuts, frame limiter) and drops
  `NFS_GLES`; `NFS_DXVK` selects the changes. The render thread runs the calls on DXVK's native device.
- Only 19 symbols of `d3d9_gles.cpp` are used elsewhere in the runtime. `dxvk_host.cpp` provides them:
  the three `dxvkAndroid*` window hooks (upstream's Android fork of DXVK had them; DXVK's SDL window system
  takes the `SDL_Window*` as the `HWND`), the game-thread and wait counters, and stubs for the on-screen
  counter, screenshot and notices. `glesUploadDecodedLevel` and `glesDrawIndexedInstanced` decline, so the
  bridge uses its general path (LockRect uploads, one draw per instance).
- The SDL window is created with `SDL_WINDOW_VULKAN` and no GL attributes (patch in `main.cpp`).
- DXVK native aborts with `DXVK_WSI_DRIVER environment variable unset` if it is not told its window system:
  `dxvk_host.cpp` sets `SDL2` before `main`. (Found with `gdb -ex 'catch throw DxvkError'`; the message sits in
  the exception object's first string.)
- `getD3D9PresentCount` comes from the bridge's own counter in this build.
- Diagnostic: `FO2_DUMP_FRAMES=<first>[,<every>[,<count>]]` writes the back buffer as `frames/frame_N.ppm`
  before the Present. The Wayland compositor could not be screenshotted (spectacle returns black), so this is
  how to look at what the game draws.

Result: the swap chain is `B8G8R8A8` 1280x720, immediate present, 4 images, on RADV (RX 9070 XT). The intro
movies, the title screen and the idle demo videos render correctly. The only DXVK warning is
`Unhandled render state 26`. Not yet checked: menus and a race (need input), performance against GLES,
window size vs. render size, the shader cache location (`~/.cache/dxvk`).

## DXVK on Windows x64, tested under Wine

`tools/recomp/build-dxvk.sh win64` cross-builds `d3d9.dll` and `dxgi.dll` from the same submodule with
llvm-mingw (`win64/llvm-mingw-x64.txt`; they import only Windows' own DLLs and the UCRT). `build-win64.sh`
now uses them in place of GLES/ANGLE/the GL loader/MojoShader and copies them beside `FlatOut2.exe`
(113 MB). On Windows `dxvk_host.cpp`:
- turns the `SDL_Window*` into the real `HWND` (`SDL_GetWindowWMInfo`; DXVK's Win32 window system makes its
  own surface, so the window needs no `SDL_WINDOW_VULKAN`),
- loads `d3d9.dll` from the exe's folder by full path (the system has a `d3d9.dll`, and this build wants
  DXVK's whatever the DLL search order says),
- compiles against the SDL 2.32 headers the exe links (upstream's SDK copy is 2.0.20).

Under Wine 11.23 (`FO2_WINE=1 tools/recomp/run.sh`, `WINEDLLOVERRIDES=dxgi,d3d9=n,b` so DXVK's `dxgi.dll` wins)
the exe reaches the title screen, the profile screen, the main menu, and a **single race on Timberlands 1** (8
cars, HUD, speedometer, damage, smoke) at 100 FPS. Videos stay off there (no FFmpeg DLLs yet), which makes
this the fast route to the menus.

Bugs found on the way (all in `0004-dxvk-renderer-and-fixes.patch`):
- The game root was cut at the last `/` only: a Windows path gave `gamedata\FlatOut2.exe` as the folder, so no
  DLL or archive was found.
- `getD3D9PresentCount()` stayed 0 with the render thread: Present runs there, not in the bridge's path, and
  `d3d9_gles.cpp` used to do the counting. Everything keyed to the frame count (key script, auto-advance,
  frame dumps) was dead. The count is kept in the render thread's Present now.
- `NFSU2_KEY_SCRIPT` compared the frame count for equality, which misses at 100 fps against the 60 Hz main
  loop; a tap is now held while the count is in `[frame, frame + len)`.

Driving the menus without hands: `NFSU2_KEY_SCRIPT="<start>;<frame>:<key>:<len>,..."` with
`FO2_DUMP_FRAMES=<first>,<every>,<count>` and `magick montage` on the PPMs. Keys: enter esc up down left right
space tab. From the title (about frame 700): Enter x2 (profile, main menu), Enter at 1400 (Single Player),
Right + Enter (Single Race), then Enter every 200 frames reaches the race.

## GLES is gone

With DXVK verified on both platforms (title, profile screen, menus and a race, Linux native and the Windows
exe under Wine), upstream's D3D9 -> GLES layer was removed from the build, as decided in `plan.md`:
`build.sh` and `build-win64.sh` have no renderer switch any more and compile neither `d3d9_gles.cpp` nor
MojoShader; `win64/gen_gl_loader.py`, the ANGLE packaging and `win64/check.sh` are deleted; patches 0001 and
0003 lost their `d3d9_gles.cpp` hunks. `build/fo2.x86_64` and `build/win64/FlatOut2/FlatOut2.exe` are the DXVK
builds. Everything before this point of the log that talks about GLES, MojoShader, ANGLE or the GL loader is
history (git has it). Vulkan 1.3 is the floor. `build/src` is rebuilt from the patches whenever one changes, so
the patch set is the source of truth: it was checked to reproduce the working tree.

## Function names

The FlatOut-2-decomp Ghidra database (`external/FlatOut-2-decomp/FlatOut2.exe.gzf`, made on the GOG exe)
names 2,213 of its 7,818 functions. Checked against the exe we lift: **all 7,818 entry points have the
same first bytes**, so the addresses carry over unchanged. `tools/recomp/ghidra/DumpNames.java` exports the
table (headless Ghidra, `build/ghidra/functions.tsv`); `tools/recomp/names.py` writes each name as a
`/* fo2name: CreateAllPlayers */` line in front of `void sub_0045DA40(void)` in the lifted C (2,204 functions
carry one; the other 9 names sit on addresses the lift has no function for). The symbols stay `sub_xxxxxxxx`:
the runtime and the lifter's tables use them. It is the last step of `lift.sh`, repeatable, and rewrites a
file only when the text changes. The names are not committed (the decomp repo has no license file); they are
regenerated from the submodule.

Biggest groups: PlayerProfile (89), lua/Lua/luaL (151), GUI (54), PropertyDb (45), GameSpy (44),
SessionClass (40), Garage (39), MenuMap, StatisticsList, SessionListClass, FileObject.

## Status

- [x] upstream and pcrecomp as submodules; `skeleton.md` corrected from upstream's findings
- [x] `lift.sh`; exe lift matches upstream
- [x] host runtime compiles for Linux x86-64
- [x] d3dx lift through the reachable filter, x87 window, exe profile — all match upstream
- [x] `build.sh`: all guest objects compile; `build/fo2.x86_64` links (120 MB)
- [x] first boot on Linux x86-64: intro videos, 3D scene, no crash
- [x] Ghidra names in the lifted C
- [x] DXVK on Linux: intro, title screen
- [x] Windows exe + DXVK under Wine: menus and a race
- [ ] played by hand: menus, a race, the pad, sound
- [x] Windows host shims and patch 0003; all host units compile with llvm-mingw
- [x] `build-win64.sh`: guest objects, link, packaging with the ANGLE fallback
- [ ] first start under Wine past window creation (with ANGLE)
- [x] first boot on Windows (Windows 11, RTX 2070, 2026-12-09): intro videos, menu; built on Windows too

## Risks

- Header drift: upstream may have changed its `recomp_types.h` beyond NFSU2's. A guest compile error on a
  macro, or wrong behaviour at run time, points there first.
- Upstream fixed a long chain of boot failures on ARM (`NOTES.md` §6). The runtime carries those fixes;
  x86-64 and Windows will bring their own.
- The `NFS_R36S` code paths assume a handheld (KMSDRM, fixed render sizes, launcher-set environment). Desktop
  windowing may need adjusting.

## SDL3

Phase 2 of `plan.md`, done for Linux and Windows. Patch `0005-sdl3.patch` ports the runtime from the SDL2
API to SDL3 (the call sites: `host/main.cpp`, `host/sdl_gamepad.h`, `host/as2_controls.h`,
`guest/guest_audio.inc`, `guest/guest_runtime.cpp`), `dxvk_host.cpp` the window handle.

- Window: `SDL_CreateWindow(title, w, h, flags)`; SDL3 centres it. No `SDL_WINDOW_SHOWN`. The dead GLES
  window branch of `main.cpp` is gone.
- Pads: `SDL_GameController*` -> `SDL_Gamepad*`. Devices are `SDL_JoystickID`s (`SDL_GetJoysticks`), not
  indices. Buttons are `SDL_GAMEPAD_BUTTON_SOUTH/EAST/WEST/NORTH` (same numbers as A/B/X/Y). Events are
  `SDL_EVENT_GAMEPAD_*` with `gbutton`/`gaxis`/`gdevice`; a button event has `down` in place of `state`.
- Keyboard: `event.key.key` and `SDLK_A..Z` (the letters' names are upper case now).
- Audio: `SDL_OpenAudioDeviceStream` with a pull callback replaces `SDL_OpenAudioDevice`. The callback
  pushes float stereo in blocks of `FO2_AUDIO_SAMPLES` frames (default 1024; also the device buffer through
  `SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES`), so the play cursor the game sees still moves in the same steps.
  SDL3 converts to the device's rate: the mixer always runs at 44100 Hz. The silent fallback is the `dummy`
  driver through `SDL_HINT_AUDIO_DRIVER`.
- Window handle on Windows: `SDL_GetPointerProperty(SDL_GetWindowProperties(w), SDL_PROP_WINDOW_WIN32_HWND_POINTER)`
  in place of `SDL_GetWindowWMInfo`.
- DXVK on Linux uses its SDL3 window system (`-Dnative_sdl3=enabled`, `DXVK_WSI_DRIVER=SDL3`). It takes the
  `SDL_Window*` as the `HWND`, as the SDL2 one did.
- Linux links the system SDL3 (`pkg-config sdl3`, 3.4.22 here), headers included; upstream's 2.0.20 copy is
  no longer on the include path.
- Windows: the official MinGW dev package (3.4.22, downloaded into `build/deps` by `build-win64.sh`) has no
  static library, so `SDL3.dll` goes beside `FlatOut2.exe`, with DXVK's `d3d9.dll` and `dxgi.dll`. The exe
  shrank from 113 to 100 MB without SDL linked in.

Checked: Linux (Wayland, PipeWire audio) and Wine 11.23 (WASAPI) both come up, run the menu path with the
key script and reach the track selection with the correct picture. Not checked by hand: the 8BitDo pad
(the gamepad code is a mechanical port), audio quality and latency by ear, fullscreen.

## FFmpeg for the videos

The menus' backgrounds and the attract demos are On2 VP3.1 in AVI; the runtime's `fo2_video.c` hands the
compressed frames to FFmpeg's `vp3` decoder (the game's own lifted decoder gave block artifacts). It used to
`dlopen` whatever FFmpeg the system had and read the structs at fixed offsets; Windows had none, so the
videos stayed off under Wine.

- `tools/recomp/build-ffmpeg.sh [linux|win64]` builds FFmpeg 8.1.4 (tarball from ffmpeg.org, SHA-256
  pinned in the script) with **only the VP3 decoder**, as shared libraries (LGPL: separate files, the player
  can swap them): `libavcodec.so.62` + `libavutil.so.60`, and `avcodec-62.dll` + `avutil-60.dll` for
  Windows. About 2 MB; no demuxer, no swscale, no asm (no nasm needed; VP3 in C is fast enough).
  `build.sh` and `build-win64.sh` build it when it is missing; the Windows ones go beside the exe.
- Patch `0006-ffmpeg-headers.patch`: `fo2_video.c` includes FFmpeg's headers for `AVPacket` / `AVFrame` / the
  pixel format names instead of its own copies of the struct heads. The codec tag goes in through the
  AVOption `codec_tag`, so no `AVCodecContext` offset is left. The libraries are looked up in
  `FO2_FFMPEG_LIBDIR` (Linux: compiled in as `build/ffmpeg/linux/lib`), then by soname (system FFmpeg 58-63
  still works as a fallback). On Windows the `dlopen` shim maps `libavcodec.so.62` to `avcodec-62.dll`, which
  Windows finds in the exe's folder.
- Checked: the intro/menu videos render on Linux, and the Windows exe under Wine 11.23 shows the menu video
  frames (`FO2_VIDEO=0` still turns them off).

## Desktop window and settings

Patch `0007-desktop-window.patch` (the handheld's "window = whole panel" does not suit a desktop):
- The D3D9 device is always created **windowed** (the bridge overrides `Windowed` and the refresh rate);
  SDL owns the window and fullscreen, DXVK presents into it and scales the back buffer. The game's own
  fullscreen request made DXVK enter its fullscreen mode on a window that was already screen-sized.
- The window starts resizable, at an integer scale of the game's back buffer that fits 85 % of the screen
  (1280x720 on a 2560x1440 screen, 2560x1440 on 4K), centred, with its **aspect locked** to the picture. The
  bridge reports the back buffer size (`dxvkHostBackBufferSize`); the main loop resizes the window once per
  change (`dxvkHostTakeBackBufferSize`, both in `dxvk_host.cpp`).
- **F11 or Alt+Enter** switch to borderless fullscreen on the desktop's mode and back (the game does not see
  the keys). `FO2_FULLSCREEN=1` or `--fullscreen` start in fullscreen. The picture keeps its aspect (patch
  0029-letterbox): the bridge presents the back buffer into a centred rectangle of the window at the back buffer's
  shape (`dxvkHostPresentRect`), and DXVK clears the rest black, so a 16:9 mode on a 16:10 or 4:3 screen gets bars
  instead of being stretched. Checked on Windows: the window pulled to 2.3:1, bars at the sides.
- **`flatout2.cfg`** (working directory or `gamedata/`): `KEY=value` lines, `#` comments. The keys are the
  `FO2_*` / `NFSU2_*` environment variables (`FO2_FULLSCREEN=1`, `FO2_VIDEO=0`, `FO2_AUDIO_SAMPLES=512`,
  `FO2_RENDER=1920x1080`, ...); a variable that is already set in the environment wins.

- **F3** cycles the performance overlay (Select + R3 on the pad; see "Performance overlay" below),
  **F12** (L1 + R2 on the pad) saves a PNG of the back buffer to `screenshots/` (the render thread
  reads it back at the next present). Patch `0008-fps-title-screenshot.patch` (the window title counter it
  had is gone, patch 0016); the key script also takes `f3` and `f12`.

Checked on Linux (Wayland) and under Wine: the menu path and a frame at the track selection. The handheld
(aarch64) keeps its fullscreen default.

pcrecomp stays at `35548b8`: nothing in the lift needs a newer one, and the 16 patches would have to be rebased
for no gain (`plan.md`, Phase 3).

Two Phase-1 leftovers that turned out not to be problems:
- DXT textures go to DXVK as they are (the CPU decode in the bridge only runs when the launcher setting
  `forceCpuTextures` is on; the log shows no "CPU DXT fallback"). Wrong, found with the texture pack (patch
  0020): upstream's main.cpp turned `forceCpuTextures` on, and the render thread's asynchronous CreateTexture
  decoded every DXT texture on the CPU to RGBA8 without that log line. Fixed there.
- `Unhandled render state 26` is `D3DRS_DITHERENABLE`, which DXVK ignores on purpose. Harmless.

## Decompiler export (first step toward readable source)

`tools/recomp/ghidra/DumpDecomp.java` writes Ghidra's decompiler output for chosen functions of the database
as one C file with each function's address and name. Run it on the project that `lift.sh` already imports:

    /opt/ghidra/support/analyzeHeadless build/ghidra P -process FlatOut2.exe -noanalysis -readOnly \
        -scriptPath tools/recomp/ghidra -postScript DumpDecomp.java build/ghidra/decomp/<name>.c '<regex>|named|all'

The first export, `player|race|session|slot|grid|lobby` (243 functions, 0 failed, a few seconds), lands in
`build/ghidra/decomp/players-race-session.c`. It is far closer to readable than the lifted code: Ghidra's
database already has the types `GameSettings`, `PlayerHost` and `Player`, so `CreateAllPlayers` shows its
loop over the four player kinds, the player-vector growth and the host's lists. What it still shows as
`field1167_0x628` or `(int)piVar4 >> 2` is what step 2 of "Readable source" in `plan.md` is for. The output is
not committed (the decomp repo has no license file), like the names.

## Pad: the left stick (patch 0009)

First hand test (8BitDo): everything worked except the left stick. Cause: upstream offers the pad to the game
as a DirectInput joystick by default and, while driving, lets the stick steer through its X axis instead of
the arrow keys. That needs the game's controller set to the pad and the steering bound to its X axis, which
upstream's launcher writes (`Savegame/am<guid>.dat`). A desktop has no launcher, so the game kept listening to
the keyboard and the stick steered nothing.

Now the pad is **not** offered by default (`guest_input.inc`, `sdl_gamepad.h`): the stick sends the arrow keys
(past 40 % of its travel, on a 15 % dead zone: `FO2_STICK_DEADZONE`), as in the menus. Steering is digital
that way. `FO2_DIRECTINPUT_PAD=1` brings the old behaviour back (proportional steering): choose the pad as the
controller in the game's options and bind steering to its X axis.

Superseded by patch 0013: with a pad, steering, throttle and brake are analog by default.

## Particle artifacts (patch 0010)

Second hand test: wedge-shaped flashes and long streaks around the sparks when ramming something. The
cause is known from upstream's GLES backend, which had a repair for it (`patchParticleStrip`): FlatOut 2's
particles (sparks, dust) are triangle strips of 24-byte vertices in one big dynamic buffer, one fixed-size
slot per particle, and the lifted particle code leaves the end of some slots unwritten (root cause in the
lifted code: not found). Those vertices read as zeros or as last frame's, and the strip runs from a spark to
there. The repair left with the GLES backend; DXVK drew the garbage as it was.

Now in the render thread's call queue (`d3d9_render_thread.inc`), before a perspective `DrawPrimitive` of such a
strip: a zero vertex becomes a copy of the one before it (a degenerate, invisible triangle), a jump of more than
4 world units to a vertex that is not doubled becomes a copy as well, and the edited bytes go to the native buffer
as a NOOVERWRITE update queued before the draw. At each DISCARD lock the ranges the strips drew from are cleared
in the buffer's guest copy, so an unwritten slot reads as zeros again. There is no switch for it: it is always on (the repaired draws are about 1,500 / 280,000 vertices in a
short race: the unwritten slots are the rule, not the exception).

Checked by eye on the frame dumps: no wedges at the sparks, the small flame at a scrape looks right. Not
reproduced: a deterministic collision with and without the fix side by side (the race is not repeatable frame
for frame), so the before/after pair is the user's observation. The real fix would be in the lifted particle
code (find what leaves the slots unwritten).

Its first version also hit the bloom's screen quad: see patch 0012.

## No switches that turn features or fixes off (patch 0011)

Policy: this is a desktop port, so every feature and every repair is always on. An environment variable may
choose a setting (`FO2_FULLSCREEN`, `FO2_RENDER`, `FO2_AUDIO_SAMPLES`, `FO2_VIDEO=0`, `FO2_DIRECTINPUT_PAD=0`,
the pad deadzone and so on, also from `flatout2.cfg`), but none brings a bug or a slow path back. Patch 0011 takes
out, with the code behind them: `NFSU2_RENDER_THREAD`, `NFSU2_D3D_SHORTCUTS`, `NFSU2_INSTANCING`,
`NFSU2_ASYNC_BUFFERS`, `NFSU2_ASYNC_STATIC_BUFFERS`, `NFSU2_ASYNC_TEX`, `NFSU2_ASYNC_TEXTURES`,
`FO2_ASYNC_RELOCKS`, `FO2_ASYNC_TARGETS`, `AS2_ASYNC_SURFACE_LOCKS`, `AS2_QUEUE_BITS`, `NFSU2_DECODE_THREADS`,
`FO2_EXP_NOBLOCK`, `NFSU2_THUNK_FAST`, `FO2_YIELD_WITH_LOCKS`, `FO2_CPUID_EDX_OFF`, `FO2_PHYSICS_HALF` (a
slow-CPU experiment that changes the handling), `FO2_CAM4`, `FO2_ENGINE_GUARD` (the engine-sound repair is
always on), `FO2_MAX_FRAME_MS` (50), `FO2_VIDEOS`; earlier `FO2_PARTICLE_FIX`, `FO2_PARTICLE_JUMP`, `FO2_SPARKS`.
Left in place: pure diagnostics (`*_TRACE`, `FO2_RT_PROF`, `NFSU2_COM_*`, `FO2_FRAME_LOG`, the key script and
frame dump), and the handheld-only settings in `main.cpp` and `sdl_gamepad.h` (`NFSU2_ROTATE`, `FO2_PAD_KEYS`,
...). Checked: Linux builds and runs to the track selection with the videos on; the Windows exe builds.

## Bloom that came and went (patch 0012)

Third hand test: the bloom was there one moment and gone the next. Without it the picture is cool and sharp
(bluish road, no glow on the grass); with it warm and soft. On the frame dumps the ratio of blue to red over the
whole frame shows it: ~0.80 without bloom, ~0.45-0.70 with it, switching from one frame to the next and then staying
for hundreds of frames, the starting grid often without.

The cause was patch 0010's particle repair. The bloom's first pass draws a screen quad as a 4-vertex triangle strip
of 24-byte vertices from the same big dynamic buffer as the sparks, but with no vertex shader (pre-transformed
vertices). The repair tells particles from the HUD by c3 (the clip w row) in the constant shadow; when the game had
set the camera matrices into c0-c9 just before the quad, c3 looked like a perspective draw, the quad passed for a
particle strip, its corners "jumped" by more than 4 units and were collapsed onto each other: an empty triangle,
no bloom, until the next synchronous call or state-block Apply made c3 unknown again. Found by logging every
queued command for 800 frames next to the frame dumps and comparing the last frame with bloom to the first one
without: the only difference in the post-effect part was a `SetVertexShaderConstantF(c0, 10)` and a 72-byte buffer
update (three vertices) right before the quad.

Fix: the repair now also needs a vertex shader the game is known to have set (`SetVertexShader` as issued, before the
redundant-call filter; unknown after a state-block Apply or Reset). Particles are always drawn with one. Checked on
800 race frames: no frame without bloom (the starting grid included), and the sparks still repaired.

Side notes from the hunt: a run under `gamescope --backend headless -W 1280 -H 720` with `SDL_AUDIO_DRIVER=dummy`
keeps test windows and sound off the desktop; the menu timing differs there, so the key script needs one less
step (`0;300:enter:5,500:enter:5,700:enter:5,1100:enter:5,1300:right:5,1500:enter:5`, then Enter every 200
frames reaches a race at ~2750). Headless runs are not repeatable frame for frame either.

## Analog driving with a pad (patch 0013)

The user: digital steering on the stick is a no-go. The game reads a DirectInput pad only through its bindings file,
and only with the pad chosen as its controller. Upstream's handheld launcher installs both (`port/pad/am<guid>.dat`,
`options.cfg`); the desktop has no launcher, so the runtime does it at start-up now (`main.cpp`,
`installPadBindings`), before the game boots:

- Pad mode when a pad is connected at start-up (`FO2_DIRECTINPUT_PAD=0`: keyboard only, as before). Without a pad
  the game is set back to the keyboard (`Controller = 0`).
- `Savegame/am444956444950000000000000028e045e.dat` (the pad the runtime announces, 045E:028E) is written once, with a
  marker `.pad_bindings_desktop_v1`. A remap made later in the game's Controls menu is kept; an older file is kept as
  `.before-desktop`. Entries 16 bytes {action, value, type, extra}; type 1 = axis, value = axis index (X Y Z Rx Ry Rz
  U V), extra = rest (low int16) and fully pushed (high int16). Steering left/right (actions 12/13) on X, 0 to
  -10000/+10000 (upstream's); **throttle (10) on Rz and brake (11) on Z**, 0 to +10000; the other actions keep
  their keyboard keys (virtual-key codes, type 0).
- `options.cfg`: `Settings.Control.Controller = 1` and that `ControllerGuid`. On a first start (no file yet) the runtime
  writes just those two lines; the game reads them and writes its full file around them (checked).
- The pad (`sdl_gamepad.h`): Z = left trigger, Rz = right trigger, each 0 (released) to 1, so both can be held. In a
  race the stick, the d-pad and the triggers send no keys for steering and pedals; the d-pad drives X with its ramp
  (as upstream), the bottom / left face buttons give full throttle / brake on the axes, and so do the keyboard's
  arrows (keyboard left / right ramp like the d-pad): in pad mode the game reads those actions only from the pad. The
  manual gearbox moves from the triggers to the right stick (up / down sends A / Z). The game's own
  `ControllerDeadzone` (0), `ControllerSaturation` (90) and `ControllerSensitivity` (90) apply after the stick dead zone.

Checked headless (8BitDo connected, the pad's own keys off with `FO2_PAD_KEYS=0` so only the axes reach the game): the
car accelerates 0-113 km/h on the throttle axis and leaves the road to the right on the d-pad's X; with
`FO2_DIRECTINPUT_PAD=0` the game gets the keyboard and no pad. The stick by hand and the Windows exe (built) are
untested.


## LAN games that do not find each other (patch 0014)

FlatOut 2 is known for LAN players who do not see each other's games. The cause, from the disassembly (`fo2.dis`):

- Two UDP sockets, both bound to `0.0.0.0` (`0x4E58B0`): port 23756 for the race, 23757 for the search, with
  `SO_BROADCAST` on the second (`0x4E4277`).
- The search query (packet type `0x18`) goes to **255.255.255.255:23757** (`0x4E48D2`), and so does the host's answer
  (type `0x19`, `0x4E4B04` / `0x5024B0`): both directions are limited broadcasts. The game never picks an interface
  and never sends a subnet broadcast.
- A limited broadcast leaves on one interface only: Windows takes the one with the lowest metric. A VPN (Hamachi,
  Radmin, ZeroTier, Tailscale, OpenVPN), Hyper-V / WSL or VirtualBox / VMware adapter takes it, and the real network
  never sees it. Upstream ran into exactly that (`NOTES.md`, "LAN with a PC": Radmin VPN at metric 1). Because the
  answer is a broadcast too, it has to work on both machines, hence "A sees B, B does not see A".
- Windows' firewall prompt at the first bind allows the program on private networks only; a network taken as public,
  or Cancel (which leaves block rules, and a block rule wins), drops the broadcasts silently.
- Side note, not followed further: `GetAdaptersInfo` is used only for the MAC of the first adapter of type 6
  (`0x502940`), which becomes an 8-byte id (`0x4FB294`, `0x4EEA65`). Since Vista a Wi-Fi adapter reports type 71, so on
  a Wi-Fi-only laptop the id is 0. Whether two such players clash was not checked. The runtime's own
  `GetAdaptersInfo` always reports type 6 with the first interface's MAC.

What the port does now:

- **Every network gets the broadcast** (`guest_network.inc`, `net::sendDatagram`, both send paths: `sendto` and
  `WSASendTo`). A datagram to 255.255.255.255 goes instead to the directed broadcast of every IPv4 network that is up
  (192.168.1.255, 10.255.255.255, ...), each leaving on its own interface. Loopback and point-to-point links (/31,
  /32) are left out; without any network left the datagram goes to 255.255.255.255 as before. The list is read
  again after 3 s. An original game on the other side would see these like the limited broadcast, but it cannot
  play with this build: the network wire format changed for games of up to 24 (patch 0019). Linux and Windows alike.
- **Firewall rule at the first start** (Windows, `win64_compat.c`, `fo2FirewallFirstStart`, called in `main.cpp`
  before SDL starts): one UAC prompt, then an elevated `netsh` deletes this exe's inbound rules (Windows' own, block
  rules included) and adds `FlatOut 2`: inbound, allow, this program, UDP, every profile. `fo2-firewall.txt` in the game
  folder then holds the exe's path; the prompt comes back only for an exe at another path, also after a decline
  (deleting the file asks again). No prompt with `FO2_LAN=0`.

Checked: Linux, a container on `docker0` (172.17.0.0/16) listening on UDP 23799: a plain datagram to 255.255.255.255
left on `enp7s0` and never reached it, the same one through `sendDatagram` (a harness around the patched functions)
did, from 172.17.0.1. The same harness built for Windows (llvm-mingw, `win64_compat.c`) under Wine 11: networks found
through `GetAdaptersAddresses`, the container reached; `fo2FirewallFirstStart` runs once (about 4 s, Wine's `netsh`
is a stub), writes the marker, and the next start asks nothing. Untested: the rule on a real Windows, and a LAN race
between two machines with this build.

## Widescreen: 16:9, 21:9, 32:9 (patch 0015, tools/recomp/hooks.txt)

The game knows 4:3 only (its own aspect setting in `device.cfg`, offset 0x88, offers 4:3, 16:10, 16:9 and 5:4, and only
narrows the vertical view, Vert-). On a wide back buffer the 3D and all 2D came out stretched. Now:

- **3D, Hor+.** Every projection passes `Screen::SetFrustum` (0x5A7130, frustum {left, right, bottom, top, near, far,
  ortho}, built into the matrix for `SetTransform(PROJECTION)`). A frustum of 4:3 shape up to 1.75 (8:3 to 3.5 for
  split screen) is widened about its centre by (render aspect) / (4:3), on a copy the argument is pointed to. The
  range is needed for the nitro effect, which widens the race camera's view more across than up (seen up to 1.43):
  an exact 4:3 test left those frames unwidened, stretched until the effect faded. Seen in a
  race: three such frustums (race camera n 1 f 55000, n 0.5 f 450, n 0.1 f 20); the square ones (env maps) and the
  orthographic ones (shadow maps) are left alone.
- **2D (HUD, menus, texts, videos) in the 4:3 middle.** `Begin2D` (0x5AB2F0) gives the device a pixel matrix of the
  full width. At 0x5AB445 (outermost section) the viewport is saved and set to the middle 4:3 of itself, at
  0x5AB49A (End2D, outermost) put back, both through the device's own `GetViewport` / `SetViewport` (`callGuest`,
  queued like the game's calls). The 2D keeps its shape and is cut at that frame, so what the game parks outside the
  picture (the highscore panel of the track menu, the end of the car carousel) stays hidden.
- New hook sites need a lift: `lift.sh` now runs upstream's scripts from a copy in `build/lift-port/` whose
  `config/hooks.txt` gets `tools/recomp/hooks.txt` appended, and lifts again when that config changes.

Checked headless at 1920x1080, 2560x1080 and 3840x1080 (frame dumps): race with the road to the screen edges and
the HUD round and centred, menus, intro video and car selection undistorted in the middle with black sides, the car
in the showroom the same shape as at 4:3. 4:3 is unchanged (factor 1). Known: full-screen 2D overlays (the
darkening behind the "start race" box, "out of track", fades) cover only the 4:3 middle; at 32:9 the HUD is small in the middle
(the race HUD goes to the edges since patch 0024, see "Race HUD to the screen edges"). The Windows exe is built, not run.

## Performance overlay (patches 0016 and 0035, tools/recomp/dxvk/perf_overlay.cpp)

**F3** (Select + R3 on the pad) cycles off -> frame rate -> everything; `FO2_PERF=0/1/2` picks the mode at start,
`FO2_PERF_LOG=<file>` writes the numbers as CSV, one row per half second, overlay on or off (benchmarks, comparing
builds). The compact view shows FPS and average frame time. The full panel sits below the lap counter.
`FO2_PERF` leaves the saved preference alone. F3 and changes in the graphics menu update the game setting.

| Line | Meaning |
|---|---|
| FPS, ms | presents per second, average frame time (half-second window) |
| 1% low, max | over the last two seconds: the 99th percentile frame time as a frame rate, the longest frame |
| CPU game | the game thread per frame, less its waits for the render thread (previous Present, synchronous calls), Sleep and guest mutexes: the lifted code, its D3D9 calls, file reads |
| CPU render | the render thread per frame (replaying the queued D3D9 calls into DXVK), less idle and Present |
| GPU | timestamp queries at the start and end of each frame, read a few frames later (DXVK submits mostly at Present, so this is close to the frame's GPU work) |
| wait | how long Present blocks: the GPU or the display (vsync) is the limit |
| draws | draw calls per frame (instanced draws count per instance) |

The graphs show the last 224 frames, newest on the right. Amber tracks frame time and mint tracks GPU time.
Each graph scales independently to twice its average, rounded up to whole milliseconds. Red marks samples
above the graph range. Missing timestamps leave gaps. GPU load (e.g. `~7%`) estimates the share of the frame spent
on the GPU from average GPU time divided by average frame time, capped at 100%. The timestamps can include
idle gaps after an early DXVK flush. They don't measure system-wide GPU utilization. A dash means no sample yet.

The render thread draws Dear ImGui into the back buffer before Present, so screenshots and frame dumps include
the panel. Its DX9 backend saves and restores game state. Patch 0035 releases the backend and timestamp queries
before a device reset or shutdown. The panel takes no input and writes no ImGui settings. The bridge reports
the end of Present (`fo2PerfAfterPresent`) and counts draws. CPU times use the existing `nfsWaitTotal` counters.

L2 + R2 no longer toggles it (it toggled the old counter): with analog driving they are brake and throttle, held
together at every burnout start.

Seen headless at 1920x1080 on Linux and under Wine (Windows build): 100 FPS (the game's own cap), CPU game ~2.2 ms,
CPU render ~0.25 ms, GPU ~0.6 ms, ~700-1300 draws in a race.

## Pad button icons (patch 0017-pad-icons-and-display-mode, tools/recomp/data)

The help bars ("<icon> SELECT  <icon> BACK", `GUI:SetHelpButtons` in the menu scripts) and in-race prompts draw by
button number from a table of 26 sprites at 0x6D76C0, filled by 0x4A5EB0: 0-15 the console pads' buttons from
`data/menu/control_keys` (`ps2_square` ... `ps2_r2`, `xbox_a` ... `xbox_trig_r`: the console versions' art, small and
of the original Xbox), 16-21 the PC keys from `data/menu/pc_buttons` (Enter, Esc, Del, ragdoll, arrows), 22-25 the
PS2 d-pad. The PC game only names 16-21. `setGuestButtonIcons` (guest_runtime.cpp) points those six at pad sprites,
as the pad mapping sends those keys:

| PC key | Xbox | PlayStation |
|---|---|---|
| Enter | A | cross |
| Esc | B | circle |
| Del (delete, highscores: the scripts' BUTTON_EXTRA) | Y | triangle |
| ragdoll (the nitro key) | RB | R1 |
| left / right arrow | d-pad left / right | d-pad left / right |

The sprites are the runtime's own: Xbox Series and PS5 glyphs from Xelu's Free Controller & Key Prompts (CC0,
`tools/recomp/data/pad_icons_src/`, LICENSE.txt there). `make_pad_icons.py` puts them into `pad_icons.dds` (512x512
DXT5, 4x4 cells of 128 px, mip chain; the game's loader takes the DXT formats its own textures have, an A8R8G8B8 file
gave sprites without texture) and `pad_icons.bed` (the game's sprite table format, 22 units a cell; the game's own pad
buttons are 17), and packs both as `data/fo2recomp/` into `tools/recomp/data/fo2recomp/fo2recomp.bfs` (bfs2004b,
tools/bfstool, 54 KB). The builds copy `fo2recomp/` beside the executable.

An archive, as the game finds no loose files: once its archives are open (data.bfs ..., listed in the game folder's
`filesystem` and `patch`), its file checks (0x54C610) and opens (0x41DB40) look in them only. At 0x520F7E in WinMain,
after both lists, the game's own 0x54C2A0 (eax: path) adds `fo2recomp.bfs`; guest_files.inc serves that name from
the folder beside the executable (the game folder is not written). At 0x4A610F, when 0x4A5EB0 has filled its table,
the game's own `LoadUITexture` (0x4B6500) loads the sprites into a list of ours. Without the archive the console
versions' icons stand in (LoadUITexture would end the game on a missing texture).

The main loop picks the set from the input last used: a key or mouse button -> keyboard, a pad button or a stick /
trigger pushed well out -> that pad (DualShock / DualSense: PlayStation, all others: Xbox); a pad present at start
counts as used. `FO2_BUTTON_ICONS=keyboard/xbox/playstation` fixes it. The game clears and refills the table when it
reloads it: a slot that no longer holds what was written is taken as the game's own again. Written only from the first
frame on (before it, the image is not mapped).

The top pad button now sends Delete in menus (`sdl_gamepad.h`), so what the bar shows on Y / triangle works (deleting
a profile had no pad button before).

## Display mode: the game's own, native on a first start (patch 0017-pad-icons-and-display-mode, tools/recomp/hooks.txt)

At start the game loads `Savegame/device.cfg` (0x44F340), applies its defaults when there is none (0x450AA0: 1280x1024,
highest details), picks the stored mode among each adapter's modes (the first one when it is not listed), then checks
the file (0x44F580: language, sound driver, adapter GUID, mode with refresh rate). A file that fails gets the defaults
again and is written back. Its setup dialog stored the GUID and the rate; it never runs here, so the file always held
a zero GUID and 0 Hz, DXVK reported the Vulkan device UUID and 59/60 Hz: every start failed. The result was the mode
found before the check: 1280x1024 on Windows, and on Linux whatever `run.sh` had written into the file from
`FO2_RENDER` (320x200, the first mode, when the monitor did not list it). Detail settings changed in the game were lost
at every start.

- The bridge reports a zero adapter GUID and every mode at 0 Hz (the window system decides the rate, DXVK presents
  into a window), each size once: the check passes and the game's settings stay.
- 0x450DD4 (between the defaults and the lookup): a first start takes the primary display's native size in pixels
  (SDL, a scaled desktop's points times its pixel density). `FO2_RENDER=WxH` forces a size at every start. Otherwise
  the stored mode stays: the one chosen in the game's options. The bridge adds that mode to the adapter's list when the
  monitor does not have it (a scaled desktop, a size above the monitor's: supersampling).
- 0x450F3C (the check failed anyway): the defaults get the native size too, so the file written back has it.
- A file from before (the failed check's 1280x1024) would now pass: `Savegame/device.cfg.recomp` marks a file set up
  by this runtime; without it, the file is set up again once.
- `run.sh` no longer writes `device.cfg` and no longer defaults `FO2_RENDER` to 1280x720.

Checked headless with a 2560x1440 output, from a device.cfg of an earlier build (1280x1024, no marker): "Savegame/
device.cfg from an older build: set up again", "Display mode 2560x1440 (the primary display (first start))"; the next
start "Display mode 2560x1440 (Savegame/device.cfg)", no rejection. Icons checked in both styles, Linux and the
Windows build under Wine.

Why the picture still looked soft at 4K: it is 4K (one-pixel steps on the geometry), but the defaults have no
anti-aliasing (MSAA 0 in device.cfg) and the 2006 textures are filtered without anisotropy. The game's own menus
offer no antialiasing (only the setup dialog did, which does not run here): 8 samples are the default now, and 16x
anisotropic filtering is always on (see "Max detail" and "HD texture pack").

## The 100 FPS cap

The game's own. Its main loop (0x57E760) waits on QueryPerformanceCounter for the next 10 ms tick, and the
simulation is a fixed 100 Hz step (0.01 s hard-wired at dozens of places in the cars' logic, upstream NOTES.md): one
picture per tick. More frames would need the renderer to interpolate between two ticks (car and camera transforms),
or the physics at another rate (all those constants); a higher cap alone only shows each tick twice.

## Force feedback on the pad's rumble motors (patch 0018)

The game drives force feedback through DirectInput effects, made for the wheels and rumble pads of 2006, and only
for a device whose axes it counted as force-feedback actuators (EnumObjects, DIDOI_FFACTUATOR, 0x5614E0); the
runtime's DirectInput pad had none, and CreateEffect answered E_NOTIMPL, so there was none. Now, when SDL reports
rumble for the pad (`SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN`), the pad's X and Y axes are actuators, the device has
DIDC_FORCEFEEDBACK, and guest_input.inc implements CreateEffect, EnumEffects, GetEffectInfo, GetForceFeedbackState,
SendForceFeedbackCommand, DIPROP_FFGAIN and the IDirectInputEffect methods (kind 5).

What the game makes per race (traced with `FO2_FF_TRACE`): a constant force (the wheel's steering force, updated each
tick: 1-2 % while driving, up to 100 % in collisions), a square wave of 75 ms for 150 ms with a fade (the crash jolt,
its magnitude the impact's), and a spring and a damper (a wheel's centring and weight). The mixer (`ffMix`) puts
constant and ramp forces and slow periodic ones (period >= 80 ms, along the wave) on the low-frequency motor, fast
periodic ones on both, envelopes and gains applied; conditions give nothing. The host's main loop sends the levels
with `SDL_RumbleGamepad` on a change and every 500 ms while running, each for 1 s (a hung game stops within a second).

- `FO2_RUMBLE=0`: no force feedback (the game sees a pad without it, as before).
- `FO2_FF_TRACE=1` logs the effects; `2` also keeps the motors still (headless tests); `3` then logs the motor levels.
  The game's own setting (Options, Controls: Force Feedback, Force Magnitude) applies as the device gain.

Checked headless (Linux, and the Windows build under Wine) with `FO2_FF_TRACE=3`: crash jolts at 27-100 % on both
motors fading over 150 ms, collision forces on the low-frequency motor, quiet while driving.

## More than 8 players (patch 0019-more-players, tools/recomp/lift-patches.txt)

Up to 24 cars in a single race (Quick Race / Single Race: you and up to 23 AI, `FO2_AI`), and up to 24 people in a
network game (below; games with the original FlatOut 2 are not supported). The limit is the game's, not the engine's:
physics, AI and rendering run per car, but the tables with one entry per player are fixed arrays of 8, in a dozen
places. The address map is Chloe's
[FlatOut2AILimitAdjuster](https://github.com/gaycoderprincess/FlatOut2AILimitAdjuster) (MPL-2.0, an ASI plugin for the
same exe), each site checked here against the lifted code; the sites it does not have were found from crashes and the
disassembly. What is where (VAs of FlatOut2.exe):

| Table | Where | 8 x | Now |
|---|---|---|---|
| player slots (name, car, type, net id) | GameSettings `[0x8E8410]` + 0x5F4 | 0x44 | EXT + 0x0000 |
| start order, shuffled 1..8 | 0x45E1F0, stack | 4 | EXT + 0x1000 |
| sorted players | InitPlayers 0x470C20, stack | 4 | EXT + 0x1100 |
| three per-player arrays | player update 0x4725C0, stack +0x20/+0x40/+0x60 | 4 | EXT + 0x1200.. |
| positions board, two flag arrays | HUD 0x4B7D6E, 0x4BD610 | 8 / 4 | EXT + 0x1500.. |
| derby scores | 0x47B880, stack +0x28/+0x48 | 4 | EXT + 0x1900.. |
| crash bonuses per opponent | player + 0x55C (structs 0x6E0 / 0xF50 / 0x740) | 0x1C | player + 0xF50, structs grown |
| colliding cars, two rings of 8 + 1 | PlayerHost + 0x209AC / + 0x209E4 | 4 | EXT + 0x1B00.. |
| car positions held at the countdown | PlayerHost + 0x20808 (0x472D30) | 0xC | EXT + 0x3000 |
| render list, vectors, InitCar, texture and list-node pools | 0x4C9C41, 0x42E1D2.., 0x49180A, 0x69D304, 0x6502C0.. | | sized for 24 |
| AI count of a single race | InitAI 0x45CD01: 7 | | `FO2_AI` |
| network routes to the peers | 0x508160 stack (13), 0x508080 stack (8) | 0xC | EXT + 0x3200 / 0x3400 |
| network pools: ReplicatedPlayer (0x278, 0x78), connections (0x6FEC), packet entries (0x24) | .data 0x69C508, 0x69C520 (static 8), 0x69C598 (static 12), 0x69C5B0 (static 2048) | | grow |
| session size, filled slots (replicated 4-bit ints, vtable 0x675560) | write 0x4F4EC0, read 0x4F4EF0, Lua 0x4F4F30 | 4 bits | 8 bits |
| mesh "*!" (each peer's message count) | 0x4E7ED0, stack | 4 x 8 | EXT + 0x4000, 4 x 24 |
| mesh "+a" (counts, 7 x 8 matrix, 8 bytes) | 0x4E7ED0 (built), 0x4E79E0 (read), stack | 0x61 bytes | EXT + 0x4100, 675 bytes, sent in 4 parts |
| message records: sent / received flags per peer | link + 0x184, ring of 17 x 0x20C, + 0x1F3 / + 0x1FF | 12 bytes | 96 bits in the same 12 bytes |
| voice codec heap (a Speex state per peer) | 0x4E1DC0, .bss 0x83ED00 | 256 KiB | 2 MiB from the game's heap |
| network heap (the mesh's peers and channels) | 0x4E1CFF, .bss 0x892510 | 277 KiB | 2 MiB from the game's heap |
| mesh session: its peers | 0x4E40EB (0x68 bytes), + 0x04, inline room for 12 | 4 | room for 24 at the end of a bigger session |
| mesh channel: a count per peer | 0x4E797F (0x54 bytes), + 0x10, inline room for 12 | 4 | room for 24 at the end of a bigger channel |
| mesh: message entries, "'" senders, messages sent / received while it waits for "+a" | 0x4E4167 (0x14C8 bytes), + 0xC / + 0x418 / + 0x4A4 / + 0xCB0 | 256 / 16 / 256 / 256 | 4096 / 512 / 2048 / 2048 at the end of a bigger mesh |
| "/" (the host announces a joiner): a count per peer already there | 0x4EA568, stack, length fixed at 0x50 | 12 x 4 | EXT + 0x4A00, room for 24 |
| link message records: the peers' ids and addresses | 0x4EABD0 / 0x4E5B80, + 0x04 / + 0x40, inline room for 12 | 4 / 0x1C | EXT + 0x8000, 96 blocks of 24 entries |
| connection manager: three lists of connections | 0x505A10 (static 0x6D9C18), + 0x1C / + 0x58 / + 0x1380 | 12 x 4 | EXT + 0x4800, 24 each |
| connection: a route byte per connection | 0x508E50, + 0x6DC0, inline room for 12 | 1 | 96 bytes from the game's heap per connection |
| connection: fields the constructor does not write | 0x508E50 (pool 0x69C598) | | zeroed first (the pool's heap blocks are not) |
| the player list of the object built by 0x50E1C0 | + 0x2488, inline room for 13 | 4 | room for 24 at the end of a bigger object |
| "t" (0x74): each player's count of the others' "t", and its copy per player | builders 0x50E420, 0x50F330, 0x50FA10, 0x50FAF0 (stack, 16 bytes), entry + 0xFE8 (0x50F100) | 12 x 8 | EXT + 0x4B00, 2 + 24 + 3 bytes; 24 x 8 at the end of a bigger entry |
| session: ready flags (a byte per player, IsReady 0x4FB590) | session + 0x1CF4, sized and cleared at 0x4EDC33 | 8 | 24 |
| replicated-object registries: objects, handles | 0x4E3FB4 / 0x4E3FD4 (0x154 bytes), 0x50D250: + 0x0C / + 0x118 | 64 / 4 | 1024 / 256 at the end of a bigger registry |
| lobby player list (8 rows shown) | `MultiplayerLobby.bed` onNeedData, update | | rows scroll; pages by itself past 8 (patch 0032) |
| players in the host's menus | `MultiplayerCreateGame.bed`, `LobbyChangeOptions.bed`, `LobbySessionDetails.bed` | 2..8 | 2..24 |

- **Lift patches.** The fix is a change to the code that addresses those arrays, so it is made in the lifted C, at
  lift time: `tools/recomp/lift_patches.py` applies `tools/recomp/lift-patches.txt` (lift.sh runs it after the lift;
  a change to the list, like one to `hooks.txt`, relifts). A patch names an instruction by VA and replaces text in
  the C of every lifted copy of it (`at`, `re`), or adds C after it (`add`); one that does not find exactly what it
  expects stops the lift. 321 patches, 1204 instruction copies. The constants (`MAXP` = 24, `EXT` = 0x960000, ...) go
  to `build/include/fo2_lift_patches.h` for the runtime. EXT is 128 KiB in the gap between the image (ends 0x941000)
  and d3dx9_30.dll (0xA00000), committed and cleared by the runtime at load.
- **Runtime** (`guest/guest_players.inc`, a new file: `win64/regen-patch.sh` now takes new files into a patch): two
  unrolled functions are replaced (`tools/recomp/skippable.txt` + hook): GetNumPlayersOfType 0x45DC80 and the
  crash-bonus reset 0x46E260; the nitro-from-crashes sum (0x46E920, unrolled for 8) gets the other opponents added
  (`fo2_players_crash_nitro`).
- **Start positions** (patch 0025-grid-along-the-road). Every race track has 8 (`startpoints`, track + 0x2EC0,
  0x50 each: position, orientation rows x / y / z at + 0x10 / 0x20 / 0x30; count at + 0x4E00, room for 100); car n
  takes entry (n - 1) % count, so cars 9.. would sit inside cars 1... Both readers (0x4B42C0 for startpoints.bed,
  hook 0x4B482A; 0x4B4910 for the binary data, hook 0x4B4A91) run inside the loader of trackai.bin (0x404870), after
  the AI paths are in memory: the AI object at [0x6B21C0], paths at + 0xB4 (0x34 each, count + 0x3F4), a path's
  sector count + 0x10 and sectors + 0x14 (0xC4 each, read by 0x40E590 as the file's record from + 0x14 on: left road
  edge + 0x2C, right edge + 0x38). The grid is continued along the road: every start position is put on the path's
  middle line (distance along, place between the edges, height above them); the positions at the same place between
  the edges form a column (the order within a row may change from row to row, Timberlands 2 does); each column goes
  on backwards, against the way the cars face, with its own row step, turned with the road. The path is the loop under
  all positions, none more than 15 m off its middle. The first version continued the grid in a straight line, which put
  the back rows in the terrain where the road bends behind the start (Desert, seen by the user), and found no grid on
  Timberlands 2 at all. Checked from the files for all tracks (a Python model of the matching): every race track but
  racing2/c gets its loop; racing2/c (its grid lies right of the AI corridor), the derby and stunt arenas and the
  garage test keep their 8: the cars past them start ghosted (the game's event 6036, as after a reset, from hook
  0x427636). In the game: Timberlands 2 (forest2/a), 24 cars, two columns 6.7 m a row, the last car 55 m back on the
  road. `FO2_GRID=0`: never extended; `FO2_GRID_LOG=1` logs every new position.
- Derby arenas (patch 0028-derby-start-ring): derby1..6 have their 8 positions on a ring of about 58 m round the
  middle, 45 degrees apart, every car facing the middle. Positions that lie like that (each within 20 % of the mean
  radius, over 20 m, facing the middle within about 25 degrees) get the new ones on the same ring between them
  (angle and radius interpolated, 0.3 m above the higher neighbour, facing the middle), one in every gap first (the
  gaps in bit-reversed order, so the first few spread round the ring), then a second: 24 cars are about 15 m apart.
  The small arenas (data/tracks/arena, positions 3 to 15 m from the middle in two facing groups) and the stunt
  tracks still keep their 8. Checked: Single Derby with `FO2_AI=23`, "arena start ring of 8 extended to 24".
- `FO2_AI=N` (environment or flatout2.cfg): AI cars in a single race, 0..23, default 7. Career cups keep 7.
- The results, derby and stunt tables (GameSettings + 0x544..0x5D4, 8 entries each in the Lua database) are written
  for the first 8 of a race only (clamped at 0x47D738, 0x47B702, 0x484AF0).

**Network games: up to 24 people.** The host chooses the number of players in its menus (Create Game, the lobby's
Change Options and Session Details offer 2..24), or on the command line with `-num_players=N` (2..24; the game's
command line is `-key=value`, parser 0x551090, and `FO2_ARGS` appends to it, e.g. `FO2_ARGS="-profilenr=1 -host -lan
-num_players=16"` / `"-profilenr=1 -join=10.77.0.1 -lan"`). Every per-peer table in the table above that was sized
for 8 or 12 has room for 24; where a message carried one field per peer, its format changed (the mesh's "*!", "+a"
and "/", the session's player counts, the "t" message). Games with the original FlatOut 2 are not supported (nor
with an older build of this port): every peer has to run this build.

How it was found (one machine, each instance in its own network namespace on a bridge inside an unprivileged user
namespace; a local harness, not in the repository): what broke past 8, in order, was the host's stack at the 9th
player (0x508080), the ReplicatedPlayer pool, the mesh's per-peer arrays, the link message records, the connection
manager's lists and the network heap (12th of 16), the connections from the pool's heap blocks (the 13th: fields the
constructor does not write held garbage, so it never got an address), the 0x50E1C0 player list (14th), then two that
only showed during a race: a joiner saw the players already in slots 9.. as not ready (the session's ready flags were
8 long) and left them out of its race, and the "t" acknowledgements covered 12 players; either way the host dropped
peers about a minute into the race (0x50FF40, a peer more than 0x30 "t" behind). At 24 the replicated-object registry
(three objects per player, room for 64) overflowed into its next vector, and a client crashed when the host left.
`FO2_NET_TRACE=1` logs the mesh messages and the network sockets. `FO2_TEST_LOBBY=N` (tests): every player in a lobby
takes a car and gets ready, the host starts the race once N are in (the game's Lua is 5.1 without `print`).

Checked headless (Timberlands 1, Quick Race, the test player not driving): `FO2_AI=23`, the grid extended to 24, 24
cars on it ("9/24" at the start, "24/24" later), 64,560 frames (about 11 minutes) with no crash, after the network
changes again 31,560 frames; `FO2_AI=15`, 16 cars, 18,600 frames; the Windows build under Wine 11 with `FO2_AI=23`,
18,600 frames, after the network changes 22,560 ("22/24"). LAN on one machine (16 threads, 60 GB; `-host
-num_players=N` / `-join`, `FO2_TEST_LOBBY=N`; each instance at 1280x720 in a headless gamescope with dummy audio):

| players | lobby | race: every peer in every 5 s statistics line | frames each | RAM (all instances) | load |
|---|---|---|---|---|---|
| 8 | all 8 on the grid | about 5 minutes, 7 peers each | 32,280 | 4.9 GB | 8 |
| 12 | all 12 on the grid | about 5 minutes, 11 peers each | 32,280 | 7.4 GB | 6 |
| 16 | all 16 on the grid | about 8 minutes, 15 peers each | 38,000 | 9.9 GB | 34 |
| 24 | all 24 on the grid (joining takes about 20 s) | about 8 minutes, 23 peers each | 47,400 | 15.0 GB | 15-29 |

No crash and no peer dropped in any of them, the end included (the host is killed first, the others after it). At
24 an instance sends up to about 1,600 packets (165 KB) per 5 s. The load includes a GPU job that ran alongside;
the 16-player run was with a build that still had trace output, before the registry fix. Not checked: a results
screen after a race of more than 8 (the test player never finishes), derby and stunt arenas with more than 8, LAN
under Wine or between two machines, online.

## HD texture pack at run time (patch 0020-texture-pack, tools/recomp/dxvk/texture_pack.cpp, tools/recomp/dxvk-patches)

The pack of tools/recomp/upscale (`pack_textures.py`: BC7 DDS files with full mip chains and `index.txt`, xxh64 of
the originals' mip levels 0-2) is swapped in at draw time; the game keeps its own textures and memory.

- **BC7 in DXVK's d3d9** (`dxvk-patches/0001-bc7-format.patch`): D3D9 has no BC7 format, so a FOURCC `BC7U` maps to
  `VK_FORMAT_BC7_UNORM_BLOCK` (`BC7_SRGB` for the game's sRGB sampling), 4x4 blocks. `build-dxvk.sh` now builds from
  a patched copy in `build/dxvk/src` (rsync of the submodule, refreshed when the submodule or a patch changes); the
  submodule stays clean. Build directories set up from `external/dxvk` start over once (`.source` marker).
- **Finding the textures**: when the game fills a whole level 0 of a DXT texture (the render thread's queued
  upload, or the synchronous UnlockRect), the bytes are hashed and looked up; the size must match too. The
  menu's textures, seen in the trace: MANAGED pool, one level, LockRect of the whole level 0.
- **The link** is a small COM object in the game texture's private data (`D3DSPD_IUNKNOWN`), so it ends when DXVK
  destroys the texture, whatever path released it. Game textures linked to one file share one replacement.
- **Loading**: a loader thread reads the files (up to 256 MB waiting); the render thread makes the BC7 textures
  (MANAGED, so Reset keeps them) after each Present (up to 96 MB a frame) and while the game is uploading (64 MB a
  call). Until then the original is drawn.
- **Binding**: SetTexture (queued and synchronous) binds the replacement; GetTexture gives the original back.
- **Filtering**: `dxvk_host.cpp` puts `d3d9.samplerAnisotropy = 16; d3d9.samplerLodBias = -0.5` in front of the
  user's own `DXVK_CONFIG` (theirs wins), on Linux and Windows. DXVK applies the anisotropy to every sampler with a
  linear minification filter, the bias to all.
- Pack folder: `texturepack/` in the game's folder, or `FO2_TEXTURE_PACK=<folder>` (`0` = off). `run.sh` sets
  `build/upscale/pack` when it has an `index.txt`. `FO2_TEXTURE_PACK_LOG=1` logs every level 0 hashed (hit or
  miss) and every replacement made.

Found on the way: the render thread's asynchronous CreateTexture (upstream, for the handheld's Mali without BC)
created every DXT texture as A8B8G8R8 and decoded it on the CPU, on the desktop too: upstream's `main.cpp` sets
`forceCpuTextures`, and the async path ignored the setting anyway. With DXVK the DXT formats now stay as they are
(4-8x less texture memory, no CPU decode); `forceCpuTextures` is off on the desktop.

Checked headless (1280x720), Linux and the Windows build under Wine: a test pack of the 58 menu, HUD and car textures
upscaled so far (172 keys): 298 levels hashed, 84 hits, 41 replacements made through the menus into a race; menus and
race draw correctly. A pack with one replacement tinted magenta (`pc_buttons`, the key icons) shows magenta icons
in the menu on both builds: the replacement is bound, with the original's UVs and alpha. DXVK logs both filter
settings.

The full pack (2728 textures, 8135 keys, 21 GB of BC7) played at 3840x2160 on Linux: menus and a race of about
110 s at a steady 100 FPS (up to 8000 queued D3D9 calls a frame); the only dips are the track load (74 FPS over
the 120 frames around it) and the return to the menu (81 FPS). Not measured yet: how many textures a track
replaces and the video memory that takes; cube maps are not replaced (the pack has only 2D textures, the
cube faces are TGA). Measured since (1920x1080 headless, forest track, menus and a race start): 258 top levels
hashed, 231 found in the pack, 222 replacements made, 1406 MB of BC7.

**Black ground at a distance (fixed in pack_textures.py).** Seen by the user on Desert Scrap Yard at 3840x2160: beside
the road a slope came out near black under its top edge, fading into the ground lower down; without the pack the
ground there is lit like the rest. The cause was the mip chain: `encode()` made each level with Pillow's
`Image.resize` on the RGBA image, and Pillow resizes RGBA with premultiplied alpha, so the colour under alpha 0 turns
black. The ground's side and road textures (`sdm_side_desert`, `sdm_side_gorge`: DXT3, alpha 0 nearly everywhere,
the gravel in the colour) are drawn with that colour: level 0 was right (mean 145), level 1 and down were black
(mean 7 at 1024 px, still 23 at 8 px). The GPU takes level 1 a few metres away, hence the slope black at a distance
and the original near the camera. Not the alpha itself: original, PNG and pack agree in their mean alpha; no index
collisions either (no texture of the game hits a key that belongs to another). A scan of every level of the pack
(each level's mean against the one above) found 140 textures with such a jump, nearly all with a low mean alpha.
`pack_textures.py` now resizes colour and alpha apart (`resize_rgba`); `--redo-alpha` encodes again every texture
whose PNG has alpha. `upscale_textures.py` had the same trap where a 2048 original's 8192 result is scaled to 4096:
12 sky panoramas (`*_background_*`) had black colour under their alpha 0 in level 0 of their PNG. They were upscaled
again on Windows (a venv with torch 2.14.1+cu126 and spandrel in build/upscale/venv-win, RTX 2070 Max-Q, about 2
minutes each; the old PNGs moved to png-sky-old/, then `upscale_textures.py --only _background` and
`pack_textures.py` for the 12 whose DDS was removed). Five now keep their colour there; in the other seven it is
dark in the original too.

## Max detail (patch 0021-max-detail, tools/recomp/hooks.txt, tools/recomp/dxvk-patches/0002)

Limits of the 2006 engine raised for today's PCs. Each is the game's own mechanism with a larger number; all are
logged at start or at each track load.

- **Antialiasing: 8x MSAA by default.** device.cfg holds the sample count (0x6D68FC, 0 = none, else 2..16) that the
  game puts into its present parameters; only the setup dialog set it. The count comes from the graphics options
  instead (Settings.Visual.Antialiasing: off, 2x, 4x, 8x; 8x until chosen otherwise, see "In-game settings" below).
  `FO2_MSAA=<samples>` forces a count without touching the files. Frame dumps and screenshots resolve a multisampled
  back buffer first (`dxvk_host.cpp`). (A `Savegame/device.cfg.msaa` of the first version of this patch is no
  longer used.)
- **Alpha to coverage** (dxvk-patches/0002, `d3d9.alphaToCoverage = True` in the runtime's DXVK_CONFIG): on a
  multisampled target, DXVK turns the alpha test of an unblended draw into coverage, as the AMD (A2M1) and Nvidia
  (ATOC) driver hacks would if the game asked for them. Foliage, fences and grids get soft edges instead of stair
  steps. Blended draws keep the alpha test: the HUD's faint panels and the speedometer's glow, which the test cuts
  off, showed as a dither pattern with coverage (seen at 4K). DXVK's own hacks depend on the vendor (on AMD through
  `D3DRS_POINTSIZE`, which particles use), so the option is ours.
- **Car reflections at 512 texels.** CreateCubemap (0x578910) makes a track's three cube maps (sky, sun highlight,
  an alpha map) from 512x512 TGA faces (`data/tracks/shared/cubemaps`), but with an edge of 128. At 0x57897D the
  edge becomes 512 (the work per texel at load is a few dot products). The bridge gives a managed one-level cube of
  256 or more a generated mip chain (`D3DUSAGE_AUTOGENMIPMAP`, level count still 1 for the game): the sharper map
  does not shimmer on a distant car.
- **Dynamic objects** (tyres, cones, boxes): `data/settings/lods.ini` FadeInDynamicRanges {0, 35, 60, 100} m, read at
  each track load from 0x5946A2, are scaled x3 where each is stored (0x5946E6, 0x594725, 0x594764, 0x5947A6), and the
  environment's MaxVisibilityDynamic (+0x1AC: 150 m on the forest track, 300 m in the menu) with them. The
  `FadeInStaticRanges` of that file are not read by the game.
- **View distance x2.** The environment reads MaxVisibility (+0x1B00, split screen +0x1B04) from the track's settings
  (0x576120-0x57618E); the far plane is MaxVisibility x (view distance % / 100 + 0.5) (0x478FC0, every frame), 1.5x
  at the game's 100 %. The forest track has 300 m: a far plane at 450 m. At 0x57618E both become twice as far.

Checked headless at 1920x1080 on Linux (8 samples and 0) and the Windows build under Wine: the log shows the values
above, 512 cube maps and the 8-sample device; foliage edges are smooth with 8 samples; a race at a steady 100 FPS
(the dips are the start, the menus and the load, the same as without). Not looked at yet: the reflections side by
side with 128, the view distance side by side (headless runs are not frame-identical), split screen.

## In-game settings (patch 0022-settings-menu, tools/recomp/data/make_recomp_archive.py, tools/recomp/lift-patches.txt)

The setup dialog of the original release (display mode, antialiasing) does not exist here, and a launcher of our own
would be one more program to start. The settings are in the game's own options menu instead: a page "Graphics
options", second after "Game options" on PC.

| Item | Setting (options.cfg) | Values | Takes effect |
|---|---|---|---|
| Resolution * | Settings.Visual.Resolution | Desktop, 1280x720 ... 5120x2160 (12 modes) | next start |
| Fullscreen | Settings.Visual.Fullscreen | on, off | at once (F11 / Alt+Enter change it too) |
| Antialiasing * | Settings.Visual.Antialiasing | off, 2x, 4x, 8x | next start |
| HD textures | Settings.Visual.HDTextures | on, off | at once (the pack stays loaded) |
| Texture quality | Settings.Visual.TextureQuality | the game's own, moved here from "Game options" | as before |
| View distance | Settings.Visual.Visibility | the game's own, moved here from "Game options" | as before |
| Performance overlay | Settings.Visual.PerformanceOverlay | off, frame rate, detailed | at once (F3 cycles it too) |

A note under the page says that the items marked * take effect after a restart. The display mode and the sample
count are part of the device, which the game creates once: options.cfg is read before that, so a start picks them up.
Changing them live would need the game's device reset path (0x5A6210) and the screen and mode structures that also
hold the size; not done.

**The settings table.** The game keeps its settings in one table at 0x69D900, {category, name, value pointer, type
(0 integer, 1 bool, 2 float, 3 string), min, max} per 0x18 bytes and ended by a null category, filled by the CRT
initializer 0x64F560. Everything goes through it: the menu scripts' `Settings.<category>.<name>` (look-up 0x452650,
write 0x452830), options.cfg (writer 0x451D80), the range checks (0x452B50, 0x452C20). When the initializer is done
(hook at 0x64FAA1) the runtime copies the game's 43 entries to `FO2P_SETTAB` in the runtime's own memory block, appends
its five (values at `FO2P_SETVARS`, guest/guest_settings.inc), and the twelve references to the table in those
functions point there (lift-patches.txt, "Settings of the runtime's own"). The game then saves, loads and checks them
like its own: options.cfg gets lines such as `Settings.Visual.Resolution = 3 --[0 .. 12]`.

Who reads them: the display mode (fo2WantedMode: `FO2_RENDER`, else Resolution, else the desktop), the sample count
(fo2ChooseAntialiasing: `FO2_MSAA`, else Antialiasing), the texture pack's bind (`fo2SettingGet(3)`), the overlay
(perf_overlay.cpp) and the host's window (main.cpp: before the game runs it reads Fullscreen from
`Savegame/options.cfg`, afterwards it follows the setting). Environment variables and `flatout2.cfg` keys still win at
the start: `FO2_RENDER`, `FO2_MSAA`, `FO2_FULLSCREEN` / `--fullscreen` / `--windowed`, `FO2_PERF`. With
`FO2_RENDER` in flatout2.cfg the Resolution item has no effect.

**The runtime's archive.** The menu is Lua in the game's archives (data/scripts/optionsmenu.bed), the captions are in
data/language/languageN.dat. `make_recomp_archive.py <game folder> <out folder>` (run by build.sh and
build-win64.sh, game folder `FO2_GAME_DIR`, default `assets/FlatOut2`) takes these files from the game
(its `filesystem` and `patch` lists, the last archive that holds a file gives it; `bfstool extract --only`), edits
them and packs them with the pad icons into `fo2recomp.bfs` beside the executable, which the runtime adds after the
game's archives, so its files take the place of the game's. With no game folder there it packs the pad icons only.
The edits check what they replace, so another version of the game fails loudly instead of getting a broken menu
(the Steam, Zoom and GoG files all work):

- optionsmenu.bed: the graphics page and its note; on PC the menu is game, graphics, sound, controller, controls.
- multiplayermenu.bed: the "Online" item (GameSpy) is taken out: party mode and LAN stay. profilesmenu.bed: `-host`
  / `-join` on the command line always mean LAN (without `-lan` they meant GameSpy). The runtime no longer injects
  upstream's OpenSpy entries "Online (PC)" / "Online (Zoom Platform)" and leaves its catalog switch out.
- languageN.dat: the file is a count, {offset, length} per text and the UTF-16 texts; the game takes the count from
  the file (0x452FC0), so new texts are appended (2224 on). languages.bed gives them their numbers
  (`RECOMP_RESOLUTION = 2225`, ...). English and German texts, English in the other languages. "Force feedback"
  becomes each language's own "Vibration" (UI_VIBRATION), "Force level" "Vibration strength" in English and German.

Checked headless at 1280x720 on Linux (and the page under Wine with the Windows build), driven by `NFSU2_KEY_SCRIPT`:
the page shows and changes its values, leaving the menu writes the five lines to options.cfg, the next start creates
the device at the saved mode with the saved sample count and shows the overlay; switching Fullscreen off makes the
window leave fullscreen right away; the multiplayer menu has party mode and LAN; the controller page says Vibration.
Not checked: the German captions on screen (the test profile runs in English), HD textures off with the pack.

## Leftovers of the handheld port taken out (patch 0023-polish)

What a player could see of the ARM64 / handheld port this runtime comes from, and of the Spanish launcher it had:
the "FlatOut 2 ARM64 port v..." notice in the first seconds and the "Update available ... github.com/badcats72"
notice (there is no launcher that checks; the version stays in the log); the bug-report link in the notice for an
unknown FlatOut2.exe; the Spanish CreateDevice error that pointed to the launcher's "Probar driver" (English now);
the DirectInput device names "Android Gamepad" / "Android keyboard" / "Android pointer" (Gamepad, Keyboard, Mouse:
the game remembers a controller by its GUID, not its name); the host name "nfsu2-android" and "WinSock 2.0
(Android)" (flatout2-pc, WinSock 2.0); "Android" in internal error texts; the PortMaster folders searched for
gamecontrollerdb.txt; the "Alien Shooter 2" banner at the top of the log. Comments and the R36S code paths that the
x86-64 builds do not compile stay as upstream has them.

## Race HUD to the screen edges (patch 0024-hud-anchoring, tools/recomp/hooks.txt)

Rule agreed with the user: on a wide screen the race HUD goes to the screen edges up to 16:9; wider screens keep a
16:9 frame in their middle. Everything else in 2D (menus, videos, notices) stays in the 4:3 middle as before.

**How the HUD draws.** The race HUD is one function, 0x4B88D0, called once per player from 0x477EE5. It lays itself
out on the game's 4:3 screen and draws nothing itself: its quads go into the 2D batch (0x5AB4C0 copies a quad,
0x5AB510 builds one; the batch pointer is 0x8DA450, 0x60 bytes a quad, x first in each 0x18 byte vertex), which is
flushed (0x5AB5D0) when the texture changes and at End2D. Texts all end in 0x54F050 (font in ecx, x and y on the
stack); a font then puts its glyphs into the same batch (0x552B90 .. 0x552E1A). The speedometer (0x4BDEA0, its
scale 0x4BE2C0) draws its needle as a rotated sprite (0x4B4D90, x on a 640 wide screen), which also ends in the
batch. The one element with geometry of its own is the minimap (0x4C5AE0, called at 0x4B9BEB): the track piece is a
textured mesh turned with the car's heading, the cars on it are quads in the batch. What looked like a "progress
line" with arrows on the left is this minimap.

**What the runtime does.** In a frame with one HUD call (split screen keeps the 4:3 middle) Begin2D (0x5AB445) makes
the 2D frame 16:9 at most instead of 4:3 and scales the 2D matrix's c0.x / c0.w into it, so the 2D keeps its shape
and its place in the middle. While the HUD runs (0x477EE5 .. 0x477EEA):

- a quad put into the batch moves by where its middle is: left third of the game's screen to the frame's left edge,
  right third to the right edge, the middle third stays;
- a text moves as a whole by where it starts (0x54F050, before the glyphs exist); its glyph quads are not moved again;
- the minimap's position ({x, y} at [esp], size at [esp+4], 640 wide) moves for the call by where its middle is and
  is put back at 0x4B9BF0; its blips follow by themselves, so the quad and text hooks leave them alone meanwhile.

The shift is (frame width - 4:3 width) / 2 in the game's 2D pixels: 213 px at 1280x720, 427 px at 2560x1080 (frame
1920). `FO2_HUD_ANCHOR=0` keeps the HUD in the 4:3 middle as before.

**Dead ends, for the record.** 0x4BB330 / 0x4BB500 / 0x4BB400 are the grey bars behind POSITION and LAP, not markers
of a progress line; keeping them in place left the bars behind. A hook on 0x4B4D90 moved the speedometer needle twice
(the batch hook moves it already) and it vanished. Finding the minimap: with DXVK the device calls do not pass the
bridge's generic dispatcher (`NFSU2_COM_SEQ` sees almost nothing); draws go through the per-method shortcuts
(`d3dDeviceCallShortcut` in guest_runtime.cpp) and the render thread's queue. The lifted code calls functions
natively, so the guest stack holds no return addresses to find a caller by; tagging the calls made between the HUD
hooks showed one draw with its own vertex buffer and two textures, the minimap.

Checked headless on Linux at 1280x720 and 2560x1080 (frame dumps in a race): POSITION and its bar, the driver's
portrait and name, the minimap with its cars at the left edge; LAP and the speedometer with its needle at the right;
messages in the middle ("out of track") stay; the music notice is drawn outside the HUD and stays where it was. Not
checked: split screen, the stunt and derby HUD variants, under Wine.

## Intro videos in 16:9 (patch 0026-video-16x9)

The intros are 1024x576 (16:9), and the game draws a video over its whole 2D screen; with the 2D in the 4:3 middle
(patch 0015) they came out squeezed. While a 16:9 video is open (`fo2_video_wide` in fo2_video.c: a slot of that
shape, until the player closes it at 0x4C8320), fo2Widescreen2DBegin gives the 2D the frame of up to 16:9 with its
matrix unchanged, so the video fills it; wider screens keep bars at the sides. Other videos (320x240) and the menus
keep the 4:3 middle. Checked on Windows at 3840x2160: the Bugbear intro fills the screen, the main menu after it is
4:3 as before.

## Objects popping up at the sides (patch 0027-camera-aspect)

The projection hook (patch 0015) widened only a copy of each frustum: the race camera kept its own 4:3 frustum
(camera+0xF0..0x108, aspect at +0x118, built at 0x4C9DC0 and 0x4CBD10), and that one also culls the objects and
fits the shadow map (0x4CCA20), so a big rock at the edge of a wide screen came in late. The camera takes its
aspect from Screen::GetAspect (vtable +0x24, 0x5AAD10): two floats at 0x69BE18 / 0x69BE1C, 4 and 3. On a screen
wider than 4:3 they get its own aspect (3 * w/h and 3) when the device is made and in the projection hook; the screen
puts 4:3 back once when it is set up (seen at frame ~438, in the menu), and for the rest of that frame the hook
still widens what comes as 4:3. From then on the frustums arrive wide and the hook leaves them. Checked on Windows
at 3840x2160 (log of the frustum shapes, frame dumps in the menus, the car selection and a race on Desert Scrap
Yard): nothing stretched.

## Windows: running and building on Windows itself

**First boot on real Windows** (Windows 11, notebook with an RTX 2070 Max-Q and Intel UHD, 4K panel at 60 Hz): the exe
built on Linux runs as it is. DXVK takes the RTX 2070; the panel hangs off the Intel GPU (Optimus), so DXVK warns
"monitors not associated with any adapter" and cannot read the refresh rate, and an immediate present blocks like vsync
at 60 Hz. The first start asks once through UAC for the LAN firewall rule. Intro videos, menu, 8x MSAA at 3840x2160 and a
clean kill were seen; a race on Windows not yet. "Spanish" and "720x480" in the start banner are upstream defaults
printed before the game's own settings apply (the Linux log has them too).

**tools/recomp/run-win.ps1** runs build/win64/FlatOut2/FlatOut2.exe from build/run/ (game in build/run/gamedata, log in
build/run/log.txt, texture pack as in run.sh). `-Background` is for tests while someone works at the machine: muted
(`SDL_AUDIO_DRIVER=dummy`), windowed (`FO2_FULLSCREEN=0`), shown without activation (`SDL_WINDOW_ACTIVATE_WHEN_SHOWN=0`)
and pushed behind all windows, outside the desktop, as soon as it exists; the frames are judged from `FO2_DUMP_FRAMES`.
`FO2_FULLSCREEN` writes itself into the game's options.cfg, so the script saves that file and puts it back.
`-Seconds N` stops the game after N seconds.

**No console window.** The exe is linked as a Windows program (`-mwindows` in build-win64.sh), so a double click
starts the game without a terminal behind it. The log still goes where it is sent: into a redirect (run-win.ps1,
`Start-Process -RedirectStandardOutput`), or, when the exe is started from a terminal without one, into that terminal
(win64_compat.c attaches to the parent's console before main). The terminal does not wait for the game to end.

**tools/recomp/package-win.ps1** packs the build to install elsewhere (e.g. LANCommander): one zip with
FlatOut2.exe, its DLLs and fo2recomp/ at the top, the game as gamedata/ (default build/run/gamedata; its Savegame/
left empty so every player starts with their own profile, logs left out), and with `-TexturePack` the HD pack as
texturepack/ (about 21 GB). The exe finds gamedata/ and texturepack/ in its working directory, the install folder.
The .bfs archives and the textures are stored, the rest deflated: 2.4 GB without the pack. Checked: unzipped into an
empty folder, it boots into the intros and makes a new Savegame/.

**Building on Windows** (Git Bash): `tools/recomp/win64/setup-windows-host.sh` puts the toolchain into build/deps:
llvm-mingw 20260826 (LLVM 23.1.0, UCRT, the version of the Linux cross builds, so the guest objects of either host link
together), glslang 16.7.0 for DXVK's shaders, meson and ninja in a venv (pyvenv). `build-win64.sh`, `build-dxvk.sh` and
`build-ffmpeg.sh` source `tools/recomp/win64/windows-host.sh`, which on MSYS gives the native tools Windows paths
(`pwd -W`), puts the toolchain on PATH and calls `python` (`python3` is the Microsoft Store alias there); on Linux it
changes nothing. `build-dxvk.sh` copies with `cp -a` where there is no rsync. `make_recomp_archive.py` builds its own
`bfstool-cli.exe` with cargo in `tools/bfstool/target/windows`. Not covered: FFmpeg (its configure and make; the
build/ffmpeg/win64 of a Linux build is reused) and the lift (`lift.sh`). The host side with a fresh DXVK takes a few
minutes, without DXVK changes under 30 s; the exe built this way starts and plays the intro.

The repository came over on exFAT, which keeps neither exec bits nor owners: `core.fileMode=false` (also in the DXVK
submodule and its submodules) and `core.autocrlf=false` are set locally, git runs with `-c safe.directory=...`.

## Pad controls by button (patch 0030-pad-buttons, tools/recomp/lift-patches.txt)

Reported from a LAN: the Controls menu showed keyboard keys for a pad, and remapping an action with the pad bound a key.
In pad mode only steering and the pedals were on the pad's axes (patch 0013); every other action stayed on its keyboard
key, which the pad's buttons sent. The game itself reads pad buttons (from the disassembly):

- The GameController (vtable 0x67B920; the input handler 0x8E844C lists the devices, +4 the count, +0x1C the list) holds
  20 bindings {action, value, type, extra} at +0x644: type 0 a key (the keyboard state 0x8D7E60), 1 an axis
  (normalised between rest and fully pushed), **2 a button** (`rgbButtons[value]` of its DIJOYSTATE2). 0x55EA50
  evaluates them, 0x553120 names them into +0x144 + 64 * action ("BUTTON %i", "<axis> LEFT/RIGHT"), 0x553220 /
  0x553360 load and save `Savegame\am<guid>.dat`.
- Remap (vtable +0x64, 0x55E700; RemapBegin +0x60 sets the action at +0x784) takes a newly pressed key first (0x55ACA0,
  Escape cancels), else a newly pressed button, else an axis pushed past 5000 from where it was. With the pad sending
  keys, the key always won: A bound Enter, B (Escape) cancelled, Y bound Delete.
- The Controls menu (data/scripts/optionsmenu.bed) lists 12 actions by `Input.CONTROLLER_BUTTON_*`: throttle 10,
  brake 11, steer left / right 12 / 13, gear up 19, gear down 18, nitro 1, handbrake 0, camera 3, reset 5, player list
  7, look back 4. It reads a name once, right after a remap (`Input.GetButtonName`).

Now:

- **Bindings** (main.cpp, installed once per Savegame, marker `.pad_bindings_desktop_v2`; a v1 file is kept as
  `.before-desktop`): throttle RT (Rz), brake LT (Z), steering left stick X, gears right stick up / down (Ry),
  handbrake B, nitro RB, camera Back, reset Y, look back LB, player list LS. Pause and the actions the menu does not
  list keep their keys (Start sends Escape).
- **Names**: lift patch after 0x553120's sprintf (0x553193, 0x553216): `fo2_pad_binding_names` (guest_runtime.cpp)
  writes the pad's names over the game's: A B X Y LB RB BACK START LS RS, LT RT, LEFT / RIGHT STICK LEFT / RIGHT / UP
  / DOWN; with a PlayStation pad (the help bars' last pad set) CROSS CIRCLE SQUARE TRIANGLE L1 R1 SHARE OPTIONS L3 R3,
  L2 R2. A new lift patch on an existing lift: apply just those lines with lift_patches.py (it stops at older patches
  it does not see as applied), a full `lift.sh` applies them all.
- **Remapping** (sdl_gamepad.h `setRemapping`, polled every frame through `fo2PadControls`): while +0x784 is set the pad
  sends no keys but Start = Escape (cancel), and afterwards none until the pad is let go (B held after binding it went
  on as Escape and left the menu).
- **In a race** the pad sends only Start = Escape, and Enter / the d-pad's up / down for the results screen; the game
  reads the rest from the pad. A / X give full throttle / brake only while no action is bound to them.

Checked on Windows (FO2_AUTOPRESS, key script, frame dumps): the menu lists the pad names; throttle remapped with B shows
"???", then B, the handbrake that had B shows "---" (the game's own), the menu stays and the file holds button 1 for
action 10; in a race Back changes the camera twice and Y resets the car. Not checked: the gears on the right stick (the
test profile drives automatic), nitro (empty at the start).

## Help bar icons centred on their labels (patch 0031-help-icons, tools/recomp/lift-patches.txt)

A user saw the replay's help bar (PREVIOUS CAR / NEXT CAR / NEXT CAM / BACK) with the key icons above the middle
of their labels. The bar's slots are drawn by 0x4AAF70 (three "icon + label" slots; the icon by 0x4B5020(x, y, w, h),
stdcall). The label is centred on the icon only when the icon is the taller of the two; otherwise both are drawn
from the same top, so an icon smaller than the label's font hangs high. The label's height is the slot's font
(esi) [+0x50] * [+0xC] * [0x6993F8], in pixels like the icon's height.

- Lift patch after 0x4AB07B, 0x4AB214, 0x4AB3B7 (the slot has stored the icon's height at [esp] and loaded its y
  into eax, pushed right after): `eax = fo2_help_icon_y(eax, esi, MEM32(esp))`, which moves y down by half (floored)
  of what the label is taller than the icon, and leaves it as it is otherwise (runtime/guest/guest_runtime.cpp).
- Checked: the main menu's bar at 2560x1440 (icon 72 px, label 66 px: no change) gives the same frame bit for bit as
  before. The replay bar itself was not reached in a test (it needs a finished race); the case it fixes is the one
  the game's own code takes when the label is the taller.

## Lobby with more than 8 players (patch 0032-lobby-pages)

The lobby's player list has room for 8 rows (the menu icons are below it, the chat to its right). It could scroll
(patch 0019), but only the player list mode (Player Details: SELECT_PLAYER) moves it, and the game offers that only
online, never on LAN: a LAN lobby of 9 or more showed the first 8 only.

- With more than 8 players the list pages through them by itself, a page every 4 s (1-8, 9-16, ..., the last page
  ending with the last player, then from the start again), and "first-last / count" stands beside the NAME label.
  ScrollNext / ScrollPrev move the list by more than a row (8 calls from the top went to the end of a list of 20),
  so the list is moved a call a frame until its first row (from onNeedData: the player shown in row 1) is the one
  wanted, goes past it, or stops moving. In the player list mode (online) the list stays where the player moves it.
- `FO2_TEST_LOBBY_FAKE=N` (tests): the lobby shows N players, the ones past the real players made up (a copy of the
  first under the name "Player n", every third not ready); nothing is sent.
- Checked (host of a LAN game, `FO2_TEST_LOBBY_FAKE=20`, 1280x720): the list showed 1-8, 9-16, 13-20, 1-8, ... with
  the right names and ready marks per row and the label to match; the lobby's menus (game options, track) and back
  worked as before.

## Readable source in the game (src/, tests/math, tools/recomp/readable.sh, pcrecomp patch 0017)

`src/` holds hand-written C11 for 92 game functions: the 3D math (`src/math`, 22 functions between `0x529F30`
and `0x52AEA0`), the rigid-body physics (`src/physics`, 55 between `0x562BB0` and `0x572E60`: bodies, joints,
hinge and its limit motor, constraint rows, box overlap, sweep and prune, the collision mesh's packed triangles:
six unpackers and their two callers, the ray's test against the grid's box, cells against a rotated box, a triangle against a box, box pairs, contact generation, clipping and culling, the joint solver's matrix, right-hand sides and impulse), the wheel, its tire and the car model's node update (`src/vehicle`, 7), a player's motion on the ground (`src/player`, 1)
and the camera paths (`src/camera`, 7 functions at 9 addresses between `0x4CF710` and `0x4D0ED0`; two pairs are the
same code on other fields). `src/README.md` explains them. `tests/math/check.py` runs their own tests; `--lift` compiles the
lifted twin of each function from `build/gen/` and compares both bit for bit on 10,000 inputs (1,190,008 results including 10,000 checks each for box axes, contact lists and box pairs),
with the exe's `.rdata` and `.data` as guest memory, so constants and tables come from the same image.

Both builds use 92 replacements listed in `tools/recomp/readable_targets.sh`. The table in
`src/README.md` maps each address to the C implementation. Linker `--wrap` redirects undefined references.
When caller and callee share a translation unit, the compiler can bind or inline the lifted function
before the linker sees the call. For example, all direct calls to the eight solver helpers are in
`recomp_0022.c` alongside their definitions in the current lift.

Before compiling, `readable_guest.py` removes the selected definitions from copies of affected units
under each platform's `guest-obj/readable/`. This keeps the calls external and leaves `build/gen/`
intact for comparison. The `host` build also refreshes affected guest objects when the list changes.
An unchanged copy keeps its timestamp.

`check.py --lift` runs 1,107,500 adapter checks. It restores the same CPU state, stack, object bytes
and free-list head before each adapter call. Tests include overlapping matrix operands, all four
word alignments of the solver stack, all four x87 rounding modes for the sweep markers and list
nodes on either side of the sentinel address. The sweep query in the game checks its limit after
writing a hit. The tests reserve a slot even for a limit of zero. The standalone C API returns
zero immediately in that case.

Use `--linked build/fo2.x86_64 --linked build/win64/FlatOut2/FlatOut2.exe` before stripping
symbols to check that each adapter replaced its lifted definition. With `--sanitize`, the tests
also check the lifted reference and the adapters under AddressSanitizer and UndefinedBehaviorSanitizer.
This caught an eight-byte store at `0x56E26E` on a four-byte boundary. The guest memory access
types now allow unaligned loads and stores on x86 hosts as well.

The joint solver's impulse (`0x572850`) sums lambda times the Jacobian rows in a loop unrolled by four. Its x
sum stays on the x87 stack except in the middle of each block, while y and z pass through float locals at other
steps; `fo2_apply_constraint_impulse` repeats that pattern and returns the spilled x, which the adapter writes
to the guest frame. `compare_solver.inc` runs all five new solver functions with 0 to 8 rows and negative
counts; dropping a single float rounding in the C fails the comparison.

The two callers of the triangle unpackers (`0x56D3D0`, `0x56D490`) call through the table at `0x69BD28`. In
`compare_triangles.inc` the lifted callers resolve that table to the lifted unpackers. The adapters let the C
do the unpacking, then replay each unpacker call for its stack and register effects (an earlier call can reach
deeper into the stack than the last one), and record the target in `g_cpu.icall_va` as the guest's indirect
call does.

The tire (`0x44E0F0` forces, `0x44F080` spin; slots 2 and 3 of the tire's method table at `0x66AA20`, `this` at
wheel + 0xF0) contains 3,970 bytes, 838 x87 instructions and no calls. Its adapter writes the
whole 0xC0-byte frame (contact point, axes, the static force and its arm, the friction coefficients), the four saved
registers, and EAX from the last `fnstsw` with its upper half from whatever EAX held before (the body's torque
address after contact, the contact flag without). `0x44F080`'s final status word depends on whether the angle was
raised by whole turns: `fcomp` pops before `fnstsw`, the loop's `fcom` does not, so TOP differs by one. The
parameters come from `Data.Physics.TireDynamics` (loader loop at `0x43ABA2`, one 0x58-byte record per surface at
vehicle + 0x1E5C). `compare_tire.inc` mixes driving situations (a rotated body, a steered wheel, near-level ground,
loader-like parameters, every fourth nearly at rest) with arbitrary finite values, and builds three rounding edges
by hand: a relaxation just below 1 that rounds to 1.0f, a driven wheel whose double speed falls to -2^-155 (9273 ×
3705353 = 2^35 + 1), and an angle just above 2π. Each fails when the C rounds there; dropping one of six other
float roundings fails too. Two `fdivp` here divide by friction times stiffness or load. The lifter emits
`_v == 0.0 ? st0 : st0 / _v` for `fdivp`, so a zero divisor would leave the dividend where the CPU gives infinity; the C
follows the CPU and the test keeps those divisors nonzero, as the game's data does.

Checked (2026-12-20): `check.py --lift --sanitize`; Linux headless race (Timberlands, `build/rotation-check`) under gdb:
`0x44E0F0` 50,025 hits and `0x44F080` 50,016 next to 11,448 of the node update (eight cars, about 1,430 race frames); 70 to 131 km/h, the guard
rail, off the track in the first bend as the key script steers nowhere. The Windows build under Wine: 70 to 122 km/h,
the same bend. The `[FO2 ENGINE] ... nan ... repaired` lines of upstream's engine guard appear in every earlier log
as well.

A player's motion (`0x46B8C0`, player in ESI, no arguments) writes 0x58 bytes at player + 0x428 and, for the local
player in a career, the profile's odometer at settings + 0x1404 (settings pointer at `0x8E8410`). The game reads the
game mode before it tests the profile's address (settings + 0xFE0) for zero, so a settings pointer of `0xFFFFF020`
would fault in the game as well; the comparison leaves that case out. The adapter writes the 0x24-byte frame (the
saved EBX below it, the wheel heading sum, the steering vector before it is normalized) and EAX/ECX/EDX from the last
path: the normalized z, the sum's address and the pose's after steering, the heading's floats without.
`compare_player.inc` builds the limits by hand: the nose at exactly ±0.99, exactly 1 m/s, a steering length squared
between `1e-5f` and `1e-5`, an odometer as small as the distance (rounding the distance first would differ), and no
horizontal heading at all (infinity times zero gives NaN in the heading's y). Each of these fails when its comparison
or rounding changes. Checked (2026-12-20): Linux headless race under gdb, 11,720 hits next to 50,080 tire updates;
the Windows build under Wine raced at 70 to 73 km/h, from fourth place to first.

The ray-versus-grid-box test (`0x56AAD0`, registers EAX cell size, ECX last cell, EDX first cell, EDI direction;
origin and 1 / |direction| on the stack, cdecl) writes its whole 0x28-byte frame and reuses the origin's argument
slot for the entry distance. ECX ends as the z slab's sign test or, when z was not tested, as the cell height's bits
with the inside flag in CL; EDX holds whether the y slab won. The x87 keeps the low corner's x and y, several sums
and the x center in double. `compare_ray.inc` builds the edges by hand: an origin exactly on a face, x and y giving
the same entry distance, an entry point less than half a float step outside the far face (only the double sum
sees the miss), and cells a few denormal steps wide, where halving rounds. The random draws for these use the
generator's high bits: the low bits of the LCG cycle with a short period and gave the doubled center only even
values. Checked (2026-12-20): Linux headless race under gdb, 38,316 hits in 1,431 frames, all from `0x4D8080`
(once per frame; its sibling `0x4D7F10` never ran); the Windows build under Wine raced the same way.

The cell box against an oriented box (`0x562BB0`, ESI first cell, EDX last cell, EAX cell size; the frame and the
reach frame on the stack, cdecl) aligns its frame to 16 bytes like the box overlap test. The callers build the
second matrix from `fabs` of the rotation's entries. The adapter writes the frame's final slots (the turned offset
with y and z as absolute values, the size, the reach, the last two margins and the zero at +0x2C). On a pass `mov
eax, 1` keeps the flags of the last `test ah, 5`, so they carry that comparison's status word, NaN included; a fail
ends with `xor eax, eax`. The comparison adds a case where the turned x is 2^53 + 1 − 2^53: summed in another order
it gives 1 instead of 0. Checked (2026-12-20): Linux headless race under gdb, 155,575 hits in 1,431 frames
(`0x5630D0` 23,792 calls, `0x570040` 12,247); the Windows build under Wine raced normally.

The triangle against a box (`0x562DA0`, ECX triangle with vertices 16 bytes apart, EDI the box's world maximum, the
minimum on the stack, EDX the matrix into the box's frame, ESI the half extents) answers in AL. EAX's high half
holds the last vertex coordinate moved through it (z once the world axes passed), AH the last `fnstsw`. The
extents come from `fcomi; fcmovnb` (low) and `fcomi; fcmovb` (high); the comparison against the lift found patch
0018. The game sums each vertex's three products in its own order (x axis: z, x, y for all three vertices; y and
z axes: z, y, x / x, z, y / x, y, z). `compare_ray.inc` builds sums whose order shows: 2^55 + 3 − (2^47 − 1) · 2^8
gives 256, 259 or 260, since 2^47 − 1 = 2351 · 4513 · 13264529 splits into two floats. Further hand-made cases: a
triangle on a face of the box, signed zeros (`fcmovnb` moves on +0 >= −0, so the low is −0), NaN. Checked
(2026-12-20), with the new lift: a gdb breakpoint on `0x562DA0` counted 12.1 million hits, but a breakpoint
stops the game even when ignored, and on a function this hot that slows the frames so much that the fixed
physics step runs many more times per frame (`0x5630D0` went from 23,792 to 704,116 calls). With only lukewarm
breakpoints the race matched the earlier runs: 49,536 wheel spins (50,016 before), 11,448 node updates
(identical), 23,832 calls of `0x5630D0`. At about 17 triangle tests per call that is some 410,000 in a normal
race. The Windows build under Wine raced as before.

The box pair dispatcher (`0x5691C0`) takes the two bodies in ESI and EDI. A body starts with
its transform and points at its shape at +0xBC. The whole box starts at shape +8. For the split
path, shape +4 points to two 24-byte boxes. The caller at `0x56939A` passes the contact limit
as the third stack argument. When two calls are needed, the dispatcher reuses that slot to
save the first count and advances the output by 56 bytes per contact.

The box collider (`0x566C40`) uses a 16-byte aligned frame and calls the basis product, polygon
helpers and an array constructor and destructor. The comparison saves 896 bytes below the guest
stack pointer to cover these nested calls. It checks all four combinations of the two shape
flags and all four limits used by the caller.

ODE's `cullPoints` (`0x566840`, points in EDX; n, m, i0 and the output on the stack, cdecl) reuses n's argument
slot as scratch for each rounded edge term and angle difference, so the adapter writes that slot too, along with
the centroid's x, the y sum, the counter, the free flags and the angles. A single point returns before ESI and
EDI are pushed, with EAX still holding the output pointer. The comparison builds polygons as the box-box clipping
leaves them, plus a symmetric triangle (an exact tie: the later point wins) and a hexagon turned by any angle with
one vertex nudged by a few ulps, where two candidates lie closer than a float can tell: the game keeps the nearest
distance rounded to float, and the double would choose differently. Checked (2026-12-20): Linux headless race,
`dBoxBox` (`0x566C40`) 808 calls and `cullPoints` none, since no contact had more points than allowed (normal
counts: 49,440 wheel spins, 11,448 node updates); the Windows build under Wine raced as before.

The comparison found a lifter bug. The hinge's limit motor (`0x56DE30`) adds a rebound when a joint hits a
stop. The exe picks the stop with `cmp ebp, 1` (the active limit), computes the speed, then
`fcom; fnstsw ax; jne`: `fcom` and `fnstsw` leave EFLAGS alone, so the `jne` tests the limit. The lifter wrote
every `fcom` into the lazy flags, and the `jne` tested the speed's sign instead: the lower stop never
rebounded, the upper stop's coefficient (`+0x14`) served both. A scan of the lifted code for flag readers
whose last writer is an x87 compare found two more, in the AI's scan of the other cars (`0x40FDA0` and
`0x40FE00`, inlined in 11 functions): `test eax, eax; fcomp; fnstsw ax; jge` takes the sign of a field at
`+0xA0` (behind `[car+0x3E4]`) to look only at cars ahead or only behind (`+0x3F0`). The lift looked at all
of them but those level with it. Patch 0017 keeps the x87 compares out of EFLAGS (`fcomi` still writes them,
as on the CPU). A lift with it differs from the one before in exactly these 23 branches and in 9,966 dropped
flag writes (diffed function by function); `lift_failures` stays 0.

Checked (2026-12-19): `check.py --lift` with the new lift (the C of `0x56DE30` follows the exe, both stops);
Linux build with all seven wraps, headless race (Timberlands, career, `build/rotation-check`): from the grid
to 129 km/h, contacts with the AI cars and the guard rail, 100 FPS; the Windows build under Wine, same run:
to 124 km/h, crashes and body damage. Not isolated: in four earlier runs the car
stayed at 0 km/h with the throttle key held (three with all four physics wraps, one with `0x56DD90` alone and an
AI car on top of it). All four had the desk's pad connected; two runs with the pad connected drove (no physics
wrap, two of them). Every run without the pad drove: two with all seven wraps, one each with `0x56AA90` and
`0x56DD90` alone. Scripted runs hide pads now: `SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000`.

## Incremental builds and standalone tests

The Linux and Windows host builds use the same source patterns as CMake and the comparison tests.
Modules under `src/*/*.c` include their subsystem in the object name. The adapter sources match
`tools/recomp/*_guest.c`. Register the symbols to wrap in `tools/recomp/readable_targets.sh`.

When rebuilding after a lift, `readable_guest.py` stages changed units until all adapter targets have been
found exactly once. Changed and retired copies invalidate their objects even if the timestamps are out of
order. The linker takes its object list from the current generated sources, so objects left over from an
older lift with more units stay out of the executable.

The CMake presets in the [README](../README.md#building) exercise the C code and build scripts with
synthetic inputs. On Linux, `test_build_inputs` checks missing and stale objects and compiles two files
with the same basename in different subsystems. The `win64` preset runs the C tests under Wine.

## Incremental CMake objects in the host build

With `FO2_CMAKE=1`, both host scripts configure Ninja in separate directories under `build/cmake/`
(`host-linux` and `host-win64`). They pass the host C compiler and optimization flags to CMake and build
`fo2_readable` and `fo2_adapters` explicitly. Building just the adapter object library can leave the
readable sources uncompiled until a CMake executable needs them.

CMake writes the object paths for both targets to `readable-RelWithDebInfo.txt`. The host linker receives
each path as one argument. Only the objects from the current source list participate in the link. The
standalone test presets use separate directories so sanitizer flags cannot leak into a host link.

## Runtime compilation with CMake

The same `FO2_CMAKE=1` path now builds the runtime as well. The host scripts prepare the patched tree,
SDL3, DXVK and FFmpeg and enable `FO2_BUILD_RUNTIME`. Only this option enables C++ in CMake. The
`fo2_runtime` target compiles the host, guest runtime, D3D9 bridge, native C files and DXVK glue.
On Windows, `fo2_win64_compat` compiles the POSIX shims separately so their definitions see the original
system headers. The host scripts pass both object lists to the existing linker.

## Shutdown with read-only files open (patch 0033)

The runtime waits up to three seconds for pending saves before flushing open files. The MinGW
`F_GETFL` shim always reported `O_RDWR`, so read-only archives kept the shutdown wait active until
the deadline. The file table now records writable handles after a successful open and drops them
on close under the same lock. The timeout and final flush are unchanged.

Checked with a scripted quit after 350 frames at 1280×720 in headless Gamescope. Wine reported
four writers before the change and zero afterwards. Linux reported zero in both runs. Both builds
logged a clean exit. A separate local check with two writers and a reader verified that the count
drops on close and that shutdown waits for the remaining writer.

## Incremental host link

With `FO2_CMAKE=1` the scripts also pass the current guest object paths to the `fo2_game` target through
`guest-objects.txt`. The link and the standalone adapter test read the same registration list.
Ninja links inside the platform-specific cache. The scripts replace the packaged executable only when
its contents differ, including after switching from a shell build.

Checked on Linux and Windows x64 under Wine with the headless smoke tests and `check.py --linked`.
The Windows image base, subsystem and stack reservation match the shell build, as does the Linux DXVK
search path. Two consecutive unchanged builds preserved both executable timestamps.

## CMake guest compilation

`FO2_CMAKE=full` runs the guest and host CMake projects in sequence. The guest project in
`cmake/guest/` keeps its own caches under `build/cmake/guest-linux` and `build/cmake/guest-win64`.
It receives the platform's compiler options one per line. Changes to the adapter registry, the
preparation script or the generated sources rerun the selection of filtered units. Compiler dependency
files track included headers. Only current objects go into `guest-objects.txt`.

The first build in this mode recompiles the generated C, including when invoked with `host`. Subsequent
builds reuse those objects. The `guest` argument stops after compiling them. For the pre-existing shell
cache, use `FO2_CMAKE=1` or leave the variable unset.

Checked against the original shell compilation with Clang and llvm-mingw. All 59 Linux objects
matched byte for byte. All 59 Windows objects matched after excluding the COFF timestamp.
The linked binaries passed the 74 adapter checks and the scripted headless shutdown on both platforms.

## Shared runtime patch preparation

`prepare_runtime.py` fingerprints the two upstream directories and the ordered top-level runtime patches.
Removing a patch or restoring older source files now invalidates the cache. Editing a lifter patch under
`patches/pcrecomp/` leaves it alone. Both build scripts stage patch application under `build/` before
replacing `build/src`. A failed patch leaves the last working source tree available. Identical files retain
their timestamps so unrelated objects do not need recompiling.

## Fullscreen transitions and SDL window queries (patch 0034)

The main thread now publishes the SDL window's pixel dimensions as one atomic value at creation
and on `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`. It also resolves the Win32 window handle at creation.
The presentation bridge reads the cached values. A back buffer change while fullscreen stays pending
until the first windowed frame, so the window takes the right aspect after F11 or Alt+Enter.

`NFSU2_KEY_SCRIPT` accepts `f11` alongside `f3` and `f12`. Checked in headless Gamescope at 1280×800
with a 1280×720 back buffer, `FO2_FULLSCREEN=1`, `NFSU2_KEY_SCRIPT='0;120:f11:20,270:f11:20'` and
`NFSU2_TEST_QUIT=420`. Both Linux and Wine reported presentation sizes of 1280×800, 1088×612 and
1280×800 in that order and exited cleanly.

The bridge now uses the same back buffer size as the main window loop. The rectangle calculation in
`tools/recomp/dxvk/presentation.h` has standalone tests for 4:3, 16:10, 16:9 and 32:9 displays, odd
pixel counts, minimized windows and very small client areas. A nonzero client area always gets at
least one destination pixel in each dimension.

## The automated race test (patch 0036, 2026-12-21)

`tools/recomp/smoke.sh race [game dir]` plays a race without hands, so that a change to the readable source can be
judged by something other than the unit comparisons. `tools/recomp/race.sh <dir>` does one run in headless Gamescope:
`NFSU2_KEY_SCRIPT` types through the profile and gender screens, the main menu, Single Player (one step to the right:
Single Race) and then presses Enter every 200 frames through race type, track, car and start. `FO2_AI=7`, no videos,
no texture pack, dummy audio, a new profile in the run directory each time; the player does not drive. The Forest track
is reached after about 3,000 frames and the run quits at 7,000 (`FO2_RACE_FRAMES`). It takes about 80 s.

Patch 0036 adds `FO2_PHYSICS_TRACE=<file>`: in the hook at `0x0056C850` (the physics step, its argument is the world) the
runtime writes one record per step with the raw bits of every body in the world's list (transform, orientation, velocity,
angular velocity, state, group, force, mass; format in the patch and in `tools/recomp/race_check.py`). `race_check.py
check` fails on fewer than 2,500 steps, fewer than 8 bodies, a NaN or infinity, or cars that did not leave the grid.
Typical result on the current build: 4,237 steps, at most 38 bodies (the cars and their loose parts), no non-finite word.
`FO2_EXE` in `run.sh` runs another executable (a reference build, or the game built from a release kit).

**The game is not deterministic**, so two traces cannot be compared bit for bit, not even of the same build.
The two runs differ from step 0: the eight cars stand on the grid in another order and at slightly different
spots, and the number of physics steps in a run differs by a few (the game steps at a fixed 10 ms and catches up with
the clock, `guest_kernel.inc`). The sources are the clock (`GetTickCount`, `timeGetTime`, `QueryPerformanceCounter` and
`GetSystemTimeAsFileTime`, which the game's own statically linked `srand` / `rand` and Bugbear's code read) and the
menus' random numbers, whose use depends on how many frames the menus took. An `srand` override in the runtime
does nothing (the CRT is in the exe, not imported), which is why patch 0036 has none. A deterministic mode would need a
virtual clock driven by the game thread's own reads, key taps applied at game-thread times, and no other thread that
the game waits for with a poll; not done. Until then the bit for bit proof is `tests/math/check.py --lift`
(about 1.2 million comparisons and 1.4 million adapter checks), and the race test catches what that cannot: a crash,
a NaN, cars that stop or fly off, a hang in a real race. **Call counts per function.** `tools/recomp/build-counts.sh` builds `build/cmake/host-counts/fo2-counts.x86_64` next
to the normal game with `FO2_CALL_COUNTS=ON` (`cmake/CallCounts.cmake`, Linux only): the adapters are compiled with
`__wrap_sub_X` renamed, and a generated file defines `__wrap_sub_X` as a counter that hands the call on. No adapter
source is touched and the normal build is unchanged. Run `FO2_EXE=build/cmake/host-counts/fo2-counts.x86_64
tools/recomp/smoke.sh race`: the executable writes `counts.txt` into the run's directory every second (the game ends
with `_Exit`, which runs no destructors), and `race_check.py counts` prints the table and lists the functions that were
not called. What is counted are the calls the lifted game makes into a readable function. A function that the game
reaches only through another adapter's replay of a call (an adapter calling another adapter) is not counted on its
own and shows as not called. In the race of 2026-12-21 with 140 readable functions the game called 73 of them directly (the LCP solver `0x00574A50` and its caller `0x00572FB0` 19,380 times, the mesh query `0x00570040` 45,940, the contact reducer `0x0056F7D0` 919); earlier, with 137 readable functions, 68 of them:
the most called are the mesh contact `0x00571080` (582,371), the LCP step `0x00574030` (32,295), `0x00573B80` (27,163),
the contact-joint pool `0x0056A850` (12,286), `0x0056D490` (triangle unpacking), `0x0052A920` (matrix product) and the
queue run `0x00565EA0`, which like the camera path, the sweep batch, the scan for touching bodies and the solver step runs
once per physics step (about 4,200). Not called directly in this race: the LDLT factor `0x005B21D0` and its two solves,
`0x005739C0`, `0x00573F50`, `0x00570910` and `0x0056AA50` (the first ones are reached only through other readable
functions, the factor only in rows the race did not produce).

## Lift time and memory with the cached DLL catalog (round 3, 2026-12-22)

The cold lift of the exe and `d3dx9_30.dll` on 16 cores took 2,442 s and peaked at 25.9 GB with the original two catalog passes.
With `tools/recomp/dll_catalog.py` (the same discovery, decoded instructions cached) it takes about 570 s through `lift.sh` and
760 s through the builder (`fo2build.py --stop-after lift`), and peaks at 5.3 GB. The generated C (65 files) and the headers are
identical to the old route's, so a player with 8 GB of RAM can lift. The remaining time is Python decoding and the exe catalog; the
Rust lifter of stage 5 targets the rest. `FO2_DLL_CATALOG=full tools/recomp/lift.sh` keeps the old route as an oracle.

## The Rust lifter route (round 4, developer only)

`tools/fo2lift/` is the Rust port of the lift chain (stage 5). Build it yourself (`cargo build --locked --release --manifest-path tools/fo2lift/Cargo.toml`) and select it with `FO2_LIFTER=rust tools/recomp/lift.sh` (`FO2LIFT=<path>` overrides the binary). It handles seed merging, the catalog, jump-table seeds, DLL preparation and reachability, the lift patches and the four x87 window steps; the lifter core and the smaller seed, rescue, naming and header steps still run in Python (round 5). Python stays the default; `FO2_DLL_CATALOG=full` still selects the original uncached Python DLL catalog. Every output is checked byte for byte against a snapshot of the Python chain (`tools/fo2lift/oracle/`, dev only).

Measured on the real game: the Rust catalog of the exe takes 6 s and 0.3 GB (Python about 4 min), of the DLL 30 s and 3.5 GB including the trace comparison (Python 415 s, 5.3 GB with the decode cache, 35 min and 26 GB before it). A cold `lift.sh` with the Rust route takes 79 s and peaks at 3.3 GB, against 757 s and 5.0 GB with Python, and its 65 generated files and 3 headers are identical. The Rust route is not in the kit or the builder yet.

