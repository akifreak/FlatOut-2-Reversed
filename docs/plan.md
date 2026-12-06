# Plan — modernising the native build

The goals for the native build after the first boots (Linux x86-64 and Windows x64, see
`recomp-build.md`). This file collects what is wanted and the plan for it. Findings and results go to
`recomp-build.md` as before.

## Wishes

1. Update the subsystems (SDL and the rest).
2. Vulkan instead of OpenGL.

Constraint, carried over: the physics stays in double precision (x87 window in double; upstream's
single-precision step is never applied).

## Decisions (2026-12-06)

- **Vulkan everywhere, always:** DXVK is the only renderer, on Linux and on Windows. No switch to the
  system's Direct3D 9 on Windows.
- **The GLES backend goes:** `d3d9_gles`, MojoShader, the GL loader (`win64/gen_gl_loader.py`), ANGLE and
  the EGL/GLES headers are removed once DXVK renders.
- Minimum GPU: Vulkan 1.3 (what DXVK 3.x needs).

## Where things stand

| Subsystem | Now | Latest | Notes |
|---|---|---|---|
| Window, input, audio out | SDL2 API, headers 2.0.20 (upstream's `sdk/include`). Linux: system `sdl2-compat` 2.32 on SDL3 3.4. Windows: SDL2 2.32.10 linked in | SDL 3.4.22 | 44 SDL functions in 5 files: `host/main.cpp`, `guest/guest_audio.inc`, three in `d3d9_gles/` |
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
