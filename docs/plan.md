# Plan — modernising the native build

The goals for the native build after the first boots (Linux x86-64 and Windows x64, see
`recomp-build.md`). This file collects what is wanted and the plan for it. Findings and results go to
`recomp-build.md` as before.

## Wishes

1. Update the subsystems (SDL and the rest).
2. Vulkan instead of OpenGL.
3. 16 players in a race. Only after the technical base (wishes 1 and 2) is done.

Constraint, carried over: the physics stays in double precision (x87 window in double; upstream's
single-precision step is never applied).

## Decisions (2026-12-06)

- **Vulkan everywhere, always:** DXVK is the only renderer, on Linux and on Windows. No switch to the
  system's Direct3D 9 on Windows.
- **The GLES backend goes:** `d3d9_gles`, MojoShader, the GL loader (`win64/gen_gl_loader.py`), ANGLE and
  the EGL/GLES headers are removed once DXVK renders.
- Minimum GPU: Vulkan 1.3 (what DXVK 3.x needs).
- Order: the technical base first (Phases 1-3), then 16 players (Phase 4).

## Where things stand

| Subsystem | Now | Latest | Notes |
|---|---|---|---|
| Window, input, audio out | SDL3 3.4.22 (ported, patch 0005). Linux: the system SDL3. Windows: `SDL3.dll` beside the exe | SDL 3.4.22 | 44 SDL functions in 5 files: `host/main.cpp`, `guest/guest_audio.inc`, three in `d3d9_gles/` |
| Rendering | `d3d9_gles`: upstream's own D3D9 -> GLES 2/3 translation (8,500 lines), shaders through MojoShader | — | Windows needs a WGL ES profile or ANGLE; under Wine only ANGLE works |
| Shader translation | MojoShader (upstream's copy) to GLSL ES | — | 8 bloom programs fail to link (upstream's known case) |
| FMV | FFmpeg through `dlopen`, structs read at fixed offsets | FFmpeg 8 (`libavcodec.so.62`/`.63`) | Breaks silently when a struct layout changes; Windows needs FFmpeg DLLs that are not shipped yet |
| Toolchain | clang (Linux), llvm-mingw 23.1 (Windows) | — | current |
| Lifter | pcrecomp at `35548b8` plus 16 patches | newer upstream | NFSU2's patches conflict with pcrecomp HEAD |
| In the guest, not replaceable | FMOD 3.75, the GameSpy SDK, the VP3 codec | — | lifted game code; only the host's Win32 layer under them can change |

## The key finding for Vulkan

The game's renderer talks to a **Direct3D 9 COM interface**. The runtime hands the guest whatever
`Direct3DCreate9` returns (`guest/d3d9_bridge.cpp`). The GLES translation is only one implementation
behind that seam. Upstream's Android lineage already ran **DXVK** there (D3D9 on Vulkan): the bridge
still has that path (`!NFS_GLES`, the `dxvkAndroid*` window hooks).

So "Vulkan instead of OpenGL" does not mean writing a Vulkan renderer. It means putting DXVK's D3D9
behind the seam:
- Linux: DXVK native (`libdxvk_d3d9.so`, WSI through SDL). DXVK native takes the `SDL_Window*` as its
  `HWND`. The R36S path already passes the SDL window as `hDeviceWindow`, so the bridge fits as it is.
- Windows: DXVK's `d3d9.dll`, built with llvm-mingw and shipped under its own name (so the system
  `d3d9.dll` is never picked up by accident). It gets the real `HWND` of the SDL window.

What goes away with DXVK: MojoShader, the GL loader, ANGLE and its four DLLs, EGL, the GLSL bloom
failures. DXVK reads D3D9 shader bytecode directly and was built for exactly this API. What has to move or
be checked: the parts of `d3d9_gles` that are not plain D3D9:
- render size vs. window size (`FO2_RENDER`)
- the present pacing and frame cap
- the handheld's virtual keyboard overlay (`vkbd`, drawn in GL)
- the PERF counters

## Phases

### Phase 1 — DXVK backend (Vulkan)

1. Add DXVK as a submodule at a release tag (v3.2). Build its D3D9 for Linux (meson, native, SDL WSI)
   and Windows (meson cross file for llvm-mingw).
2. `build.sh` / `build-win64.sh` link DXVK's `Direct3DCreate9` instead of compiling `d3d9_gles`. Until
   step 5 is done, the GLES build stays available as the reference to compare against.
3. Bridge: the R36S render-thread path with DXVK's device. Window handle per platform: `SDL_Window*` on
   Linux, the HWND on Windows. Check the device flags the bridge sets (`D3DCREATE_MULTITHREADED`,
   back-buffer count; the bridge comments already cover DXVK's frame latency).
4. Port what `d3d9_gles` did beyond D3D9 (render size, pacing; drop `vkbd` on the desktop).
5. Compare against the GLES build: intro videos, menu, a race, same scenes. Look for missing geometry,
   bloom, fog, gamma, alpha test.
6. Windows: run the exe with DXVK under Wine (Wine's Vulkan goes straight to the host driver), then
   on real Windows.

7. Remove the GLES backend: `d3d9_gles/`, MojoShader, the GL loader, ANGLE packaging, EGL/GLES headers,
   the `NFS_GLES` paths in the bridge. Drop the GLES and ANGLE parts of `recomp-build.md` to history.

Done when both platforms render the game through DXVK with no regressions against GLES, and the GLES code
is gone.

### Phase 2 — SDL3

1. Vendor the SDL3 headers (3.4) in place of upstream's SDL2 2.0.20 ones. Linux links the system SDL3;
   Windows links SDL3 statically.
2. Port the 44 call sites: window and events (`main.cpp`), audio (`guest_audio.inc`: SDL3's
   `SDL_AudioStream` model), input (game controller -> `SDL_Gamepad`, joystick, keyboard),
   window handle (SDL3 window properties instead of `SDL_GetWindowWMInfo`).
3. DXVK's WSI switches to SDL3.
4. Test the pad (8BitDo), keyboard, audio latency, fullscreen and window modes.

Done after Phase 1 on purpose: the GLES backend is retired by then, so its SDL code needs no porting.

### Phase 3 — the rest

- **FFmpeg:** build against the headers instead of reading structs at fixed offsets. Either link it, or
  keep `dlopen` with accessors from a small shim compiled against the headers. For Windows, ship FFmpeg's
  DLLs or link a minimal decoder build (only the codecs the game's videos use).
- **pcrecomp:** move to a newer upstream only if it brings fixes the lift needs. The 16 patches would
  have to be rebased first.
- Desktop polish from the R36S defaults: window mode and resolution without environment variables, a
  config file or launcher.

### Readable source, step by step (alongside the phases)

2026-12-20 — [143 game functions in C11](../src/README.md): the 3D math, the rigid-body physics (bodies, joints,
the hinge and its limit motor, constraint rows, box overlap, sweep and prune, the unpacking of the
collision mesh's triangles, the ray's test against the mesh grid's box, a box of grid cells or a triangle against a rotated box, box pairs, contact generation, clipping and culling, the joint solver's system and impulse), the wheel and its tire (the slip, the
friction curves and the forces the tire puts on the car, then the wheel's spin), the update that moves a car
model's nodes after the physics step (the wheels, the axles, a spinning part), a player's motion on the
ground (position, heading, travel and steering direction, smoothed acceleration) and the camera paths (the
Catmull-Rom curves that move a camera's position, target and field of view along keyframes). The last two are
the first pieces of the per-object transforms and camera data that the rebuild's upscalers need. `python3
tests/math/check.py --lift` compares each with its lifted twin, bit for bit. All 143 run in the game through
`--wrap` adapters (`tools/recomp/readable_targets.sh`). The comparison found a
lifter bug (pcrecomp patch 0017, `recomp-build.md`; a second, NaN in `fcomi` conditions, is patch 0018) that had changed the hinge stops and the AI's look at the
other cars. Since then the work went on through the rest of the physics range (0x562000-0x576000): the sweep and prune boxes, the world's handling of bodies, the scan for touching bodies, the solver's step and the constraint of a joint. The track is finished: the world step `0x0056C850` and the narrowphase `0x005692B0` are readable, linked in and called by the game in the race test (6,817 calls in one race). What stays lifted under the step are the targets it reaches through callbacks and vtables (the body callbacks, other joint classes). `tools/recomp/smoke.sh race` plays an automated race against the readable functions and counts how often the game calls each (`docs/recomp-build.md`).

Where things stand (2026-12-06): 2,213 of 7,818 functions have a Ghidra name (28 %), about 20 % of the code
by size; only ~1,640 are real names (the rest is compiler plumbing: `Unwind@`, `Catch@`). The lifted C
(5.4 million lines) is one line per x86 instruction on global registers: no variables, structs or types. A
named function is still assembly underneath.

The way up, subsystem by subsystem, starting where Phase 4 needs it (race setup, players, session):
1. Export Ghidra's decompiler output for the functions of a subsystem (`tools/recomp/ghidra/`, a script like
   `DumpNames.java`), next to the address and name.
2. Name the structs and fields (the race struct with its slot array, the player, the session) in the Ghidra
   database, so the decompiler shows `race->slots[i].x` and not `[ebp+0x628]`.
3. Write the result down as readable C per subsystem (`src/<subsystem>/`), checked against the lifted code:
   the same inputs give the same state. A function that is rewritten replaces its lifted twin through the
   lifter's hooks; the rest stays lifted.
Not a goal in one go: the whole game as source. A subsystem is done when the lifted functions it replaces are
gone and the game still plays the same.

### Phase 4 — 16 players

Starting point: `player-count.md`. The session already holds 15 (the script mod); 16 needs a 4-bit field
(`MaxPublicSlots`) to grow. The race itself stops at **8**: `CreateAllPlayers` (`0x45da40`) builds the
grid in a fixed inline array of 8 slots (stride `0x44` at offset `0x628` of the race struct), and the
fields right behind it (`0x9b8`-`0x9c4`, the player vector) rule out simply raising the loop bound.

The recomp does not lift that limit by itself: the lifted code keeps the game's memory layout one to
one. What it changes is the cost of the surgery. Code can be added anywhere (no code caves), the lifter
has hooks before any address, and the Linux build debugs with gdb and host-side logging.

1. Find every access to the slot array. A first scan of the exe: 4 `lea [r+0x628]` (base loads,
   `0x45da4c` among them) and 14 `imul ...,0x44` near a displacement in `0x628`-`0x848`. Heuristic; to be
   confirmed one site at a time.
2. Move the slots to a 16-entry array of their own (guest heap, one per race struct) and point those
   accesses at it, in the lift (per-instruction rewrites) or with hooks.
3. Offline first: a single race with more than 8 AI cars. No network involved, and it shows the next
   fixed-8 structure straight away (HUD, results, cameras, sound, AI, physics are all candidates).
4. Then LAN with 9-15 players, then 16 (widen `MaxPublicSlots`, or test 15 public + 1 private slot).
   Every player needs the same modified build; the original game cannot join such a session.

## How the work is done

Agents run the work in rounds: Opus plans, Astra (GPT-6.3) reviews the plan, Sonnet, GPT-6.2 Sol and a local model implement in parallel in separate git worktrees, then the round is integrated and tested, and the loop starts again. The rules are in [AGENTS.md](../AGENTS.md). There are two tracks: the readable physics up to the world step, and automatic releases. The user is not in the loop and is asked only on the stop conditions listed there.

## Automatic releases (decided 2026-12-21)

Players download a small launcher (Rust with GPUI, like Longshot; an exe on Windows and an AppImage on Linux), point it at their own FlatOut 2 folder, and it builds the game on their PC from a kit that contains nothing from the game. CI builds the kits and launchers on every push but publishes nothing. A release `vX.Y.Z` is created on purpose by a dispatch of `release.yml` as drafts (the player release with the two launchers, and `kit-<commit>`); the loop runs the gate against the drafts, and the user signs `SHA256SUMS` (minisign) and publishes. There are no nightlies. Later the lift is ported from Python to Rust (`tools/fo2lift`, checked byte for byte against the Python lift; every step is done: catalog, seeds, lift with SIMD, writer, lift-patches, lw, profile and tables, and `tools/recomp/lift.sh` uses it by default, with `FO2_LIFTER=python` as the oracle route), so the kit needs no Python. Details and stages: the roadmap in `~/.opencode/plan/roadmap.md`, and `docs/release.md` once it exists.

## Long term: the rebuild

The readable source (above) leads to a modern rebuild of FlatOut 2. Wanted for its renderer (2026-12-19):
"all the bells and whistles".

- **Native Vulkan only**, one backend (decided 2026-12-19). No DirectX 12: without frame generation
  every wanted feature runs on Vulkan. Same line as the recomp, which stays on DXVK (decision of
  2026-12-06).
- **Upscalers:** DLSS, XeSS, FSR.
- **HDR output** (decided 2026-12-19), in two steps. First the cheap way: the tonemapper gets an HDR10
  output beside the SDR one, and what glows is turned up past SDR white: sun, sky, headlights and lamps,
  sparks, fire and explosions, highlights on the paint. Later the thorough way: lighting and sky set up
  in HDR. Textures stay as they are (surface colours stay 0-1, HDR is about light). Needs an HDR screen
  to tune.
- **Not wanted:** frame generation, DirectX 12, low-latency modes (Reflex, Anti-Lag, XeLL) (all decided
  2026-12-19).

Where the upscalers stand on Vulkan (checked 2026-12-19): DLSS and XeSS run on Vulkan. FSR 4 got
Vulkan in FidelityFX SDK 2.4.0 (2026-10-28); AMD ships its runtime as Windows DLLs only, with no Linux
build. XeSS frame generation, the one DirectX-12-only feature, is not wanted.

FSR per platform (decided 2026-12-19): Windows gets FSR 4. Linux gets the newest FSR 3.x, which is open
source and can be built for Linux; FSR 4 follows once AMD ships a Linux runtime. Both go through the same
FidelityFX API (`ffxCreateContext`; the version is picked at run time), so the upgrade swaps the library,
not the renderer code.

What this asks of the readable source now: the upscalers and HDR need data the original renderer never
produces. That data has to be recoverable from the game code:
- **Motion vectors:** last frame's transform for everything that moves: car body, wheels, loose parts,
  the driver ragdoll, dynamic track objects, particles. The structs of the scene and render objects
  have to be known, not just the physics.
- **Camera:** projection and view per frame (jitter is added on top), and every camera cut (replay
  cameras, crash camera, race start) as a reset signal for the history.
- **UI separately:** HUD and menus drawn after upscaling, at the output resolution, not into the 3D
  scene.
- **Transparency:** smoke, sparks, glass and dust drawn so they can be marked for the upscaler
  (reactive mask).
- **What glows** (for HDR): which materials, particles and parts of the sky are light sources, read from
  the game's own data (material flags, particle types), so they can be turned up past white.
- **Physics tick vs. frame rate** (for high refresh rates, not for the upscalers): rendering
  interpolates between physics states, so frame rate and physics rate are independent of each other.

## Status

- Phase 1 (DXVK): **done for both platforms** (Windows tested under Wine only). Open from it: window size
  vs. render size and aspect, the on-screen counter and screenshots, frame pacing (immediate present now),
  and the DXT path (the render thread still converts to RGBA, where DXVK could take DXT as it is).
- Function names from the Ghidra database: in the lifted C (`recomp-build.md`).
- Phase 2 (SDL3): **done for both platforms** (`recomp-build.md`, patch 0005). Open: a hand test with the
  pad and the audio. The Windows build ships `SDL3.dll` beside the exe (no static MinGW library).
- Phase 3, FFmpeg: **done** (`recomp-build.md`, patch 0006): a VP3-only FFmpeg built from source, shared
  libraries, headers instead of struct offsets; the videos now also play under Wine/Windows. The rest of
  phase 3: pcrecomp stays pinned (no fix needed), and the desktop window and `flatout2.cfg` are done
  (patch 0007).
- Phase 1 leftovers: the window and aspect are done (patch 0007), the counter (F3, in the window title) and
  screenshots (F12, PNG) too (0008). The DXT path and render state 26 were no problem. Patches 0029 and
  0034 preserve the picture aspect in fullscreen and on returning to a window. The Linux and Wine smoke
  tests check both transitions. Frame pacing with immediate present and the runtime limiter still needs
  testing on more setups.
- Phase 4 (more players): done beyond the plan, 24 cars in a race and 24 players on a LAN (`recomp-build.md`, patches 0019 and 0032).
- Releases: no nightlies. `v0.1.0` (2026-12-23, layout 1) and the earlier nightlies are to be removed by the user. Releases are `vX.Y.Z` as drafts from a dispatch, gated by the loop and signed and published by the user (`docs/release.md`); the launcher reads published layout-2 releases only, verifies the minisign signature before using any hash and offers a self-update for verified ahead commits. The first signed release is still to come.
- Readable source: 143 functions (2.5 % of the code by size). The physics range 0x562000-0x576000 is the current track; see the section above.
