# FlatOut 2 — Binary Skeleton

Target: `assets/FlatOut 2 GoG/FlatOut2.exe`
SHA-256: `612c6c45d6e675b11751fedb3a11d7674fa381cda1921ec852073464c3d5ba20`
Build date: 2006-11-07 · PE32 x86 · image base `0x400000`
Analysis: Ghidra 12.1.2 via REA · 6,999 procedures, 5,321 strings

The GOG and Steam builds share a **byte-identical `.text`** (MD5 `59c3e481abaed7302c9cdcf8fb5ab6c1`,
2,428,889 bytes). Community findings for either apply to both.

The PE references `FlatOut.pdb`, GUID `19a2b69a-aa10-48f2-a843-c38088234c6f`, age 1.
The PDB is not shipped. If a copy ever surfaces matching that GUID, it yields real names
and types for every function.

## Startup chain

```
entry (0x602638)                  MSVC CRT startup — heap, TLS, locale, argv
  └─ WinMain (0x520ed0)
       ├─ timeGetTime → 0x6008ab        seed RNG
       ├─ "setup" / "-setup" → flag @ 0x8da684
       ├─ CoInitializeEx
       ├─ 0x520aa0("4.09.00.0904")      DirectX 9.0c version gate; fails → dialog 0x83, exit
       ├─ 0x529ed0, 0x520e10 ×2         early init
       ├─ 0x6000c0(cmd, "-binarydb")    dev flags, still live in the retail build
       ├─ 0x6000c0(cmd, "-bedit")
       ├─ 0x5595f0, 0x521510, 0x524d70
       ├─ 0x452070, 0x4522b0, 0x452d80  platform-layer init ×3
       ├─ malloc(0x20044) → 0x51c520
       ├─ malloc(0x2008)  → 0x551090    0x400-dword table + tail ptr @ [0x801]
       ├─ 0x550f90, 0x451b70
       ├─ run = 0x520cf0()              ← init + run (see below)
       └─ if (run) 0x5211c0()           ← shutdown
```

`0x520cf0` — init and run:

```
0x450ba0(cfg@0x8da71c, hInstance, 0, setupFlag)   != 1 → abort; setup mode → return 0
0x5210e0()                                        bool gate
0x452070()  if 0x8da680
0x451d80(&0x69c128)
0x551220(0x8da568)                                retried once on -1 (device init w/ fallback)
0x520bb0()  on failure path
0x521360(0,0)                                     copyright splash + timer teardown
```

`0x5211c0` — shutdown. A flat sequence of refcount-decrement-then-release blocks over
~8 globals, each `if (--count == 0) { vtable->dtor(1); ptr = 0; }`. The `(1)` argument is
MSVC's scalar-deleting-destructor flag. Engine singletons are manually refcounted, not RAII.

## Cluster map

Function addresses group into bands that almost certainly mirror the original module layout:

| Range | Role (inferred from call sites) |
|---|---|
| `0x401000`–`0x41ffff` | low-level utility / allocator helpers |
| `0x420000`–`0x45ffff` | platform + window + render-device layer |
| `0x4e0000`–`0x4fffff` | (unclassified; `0x4e1f90` is first shutdown call) |
| `0x520000`–`0x52ffff` | app orchestration: WinMain, init, shutdown, splash |
| `0x540000`–`0x55ffff` | engine services: textures, audio objects, resources |
| `0x5c0000`–`0x5e4fff` | networking (WS2_32 call sites cluster here) |
| `0x5f7000`–`0x651fff` | MSVC CRT + STL, **plus FMOD 3.75 and the VP3 codec** (below) |

Finer landmarks, from the ARM64 port (`external/flatout2-portmaster`, same exe, MD5
`1f8cae2b47276ca134750ba438aa35ca`; `config/hooks.txt`, `docs/NOTES.md`):

| Address | What |
|---|---|
| `0x411000`–`0x422000` | the game's sound layer (calls into FMOD) |
| `0x44F340` / `0x44F580` | load / check `Savegame/device.cfg` (adapter GUID, display mode) |
| `0x450AA0` | graphics auto-configuration (rewrites `options.cfg` when the mode check fails) |
| `0x4C8F00` / `0x4C8890` / `0x4C8320` | AVI player: open / decode one frame / close. Accepts only `vp31` (On2 VP3.1), check at `0x4C90E1` |
| `0x4E58B0` | LAN network thread; packet handler `0x506160`, `sub_005070C0` |
| `0x520BB0` | boot movies (nvidia, empire, bugbear, intro) — the call on the "failure path" above |
| `0x524276` | Lua chunk reader (after a read) |
| `0x55AAD0` | the `WH_KEYBOARD` hook procedure |
| `0x560F3C` | AMD memcpy, ends in a computed jump into a 16×`movsd` sled |
| `0x562000`–`0x575000` | physics; world step `0x56C850` (fixed 100 Hz, `dt` as argument, `ret 8`) |
| `0x5AD450` | generic mesh draw; HUD `0x5AB5D0`, billboards `0x59ED70`, post-processing `0x5A7F80` |
| `0x5B06A0` | adapter mode list: rejects modes under 512×384 (compares at `0x5B06FA` / `0x5B0708`) |
| `0x5B0F50` | the 1 MB dynamic vertex buffer ring |
| `0x615000`–`0x61F000` | FMOD 3.75 |
| `0x63A000`–`0x64F000` | VP3 video codec (SSE2 IDCT at `0x649360`, `0x649860`) |

So the last band is not all free runtime: game code is roughly `0x401000`–`0x5f7000`
≈ **2.0 MB of 2.43 MB (~85%)**, but FMOD and the video codec inside the CRT band must be
ported (or replaced) too.

## Dependency surface

This is what actually drives recomp difficulty — every external call is a seam you
must either reimplement or shim.

**Graphics** — `d3d9.dll::Direct3DCreate9`, and only **three** D3DX functions:
`D3DXLoadSurfaceFromMemory`, `D3DXSaveSurfaceToFileA`, `D3DXCreateEffect`.
Bugbear wrote their own math and mesh code. The D3DX surface is tiny; the real work is
the D3D9 fixed-function/shader API itself.

**Audio** — **FMOD 3.75, linked statically** (`\Library\fmod375_win32\...`) with its own
Ogg Vorbis. FMOD loads `dsound.dll` at run time (`LoadLibrary` + `DirectSoundCreate`),
which is why DirectSound is missing from the import table; the `WINMM` `waveOut*` imports
are FMOD's fallback output, `MSACM32` `acmStream*` its decoder for compressed WAV. The leaked
paths `.\src\format_asf.cpp` / `.\src\output_asio.cpp` are FMOD's own sources. Addresses
(from the ARM64 port, `external/flatout2-portmaster/docs/NOTES.md`): `FSOUND_Init` `0x61A3A9`,
called at `0x4207AA` as `(mixrate, 64, 0x2000)`; `FSOUND_3D_SetAttributes` `0x61AB73`;
`PlaySound` `0x616054`; distance gain `0x61D375`. The game's sound layer is `0x411000`–`0x422000`.

**Input** — **DirectInput 8, loaded at run time** (`LoadLibrary("dinput8.dll")`), so it does
not appear in the import table either. The keyboard is read **only through a `WH_KEYBOARD`
hook**, `SetWindowsHookExA(2, 0x55AAD0)`; DirectInput is used to look for joysticks and
then released. Pad bindings are stored per device GUID in `Savegame/am<guid>.dat`
(20 actions × {action, code, type 0 key / 1 axis / 2 button, axis words}).

**Networking** — `WS2_32` overlapped UDP: `WSASendTo`, `WSARecvFrom`,
`WSAWaitForMultipleEvents`, `WSACreateEvent`, plus `iphlpapi::GetAdaptersInfo`.
Custom async netcode for the game itself; online matchmaking goes through a statically
linked **GameSpy SDK** (the ARM64 port v2.3.0 points it at OpenSpy). LAN sessions use UDP
ports 23756 and 23757.

**Threading** — `CreateThread`, `CreateEventA`, critical sections, `Interlocked*`.
Multithreaded, so port order needs to respect the threading model.

**C++ runtime** — iostreams and locale are linked in (`std::ios_base`, `std::locale`,
`std::_Fiopen`), and RTTI/EH are present (`type_info`, `exception`).

## Analysis caveats

- **Ghidra left gaps.** The `PeekMessageA` call site is at `0x4514a0`, which resolves to
  *no* function — `FUN_004513b0`'s body was cut at `0x45147a` by a terminal call to
  `0x619fa9`. The message pump and window proc sit in unclaimed bytes and need functions
  created manually. Expect more of this around no-return calls.
- **One symbol is bogus.** Ghidra labels `0x4fba20` as
  `Concurrency::details::WorkSearchContext::ResetBias`. ConcRT is VS2010+; this is a 2006
  binary. That is a FunctionID false positive — ignore it.
- `TORQ_CX_` (16 KB) and `WILK_DX_` (4 KB) are non-standard PE sections present in both
  the GOG and Steam builds, so they come from Bugbear's own build, not a store wrapper.
  Contents not yet examined.
