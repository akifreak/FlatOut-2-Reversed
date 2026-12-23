# fo2launcher: frozen interfaces (round 5)

Crates: `core/` (`fo2launcher-core`, no GUI dependency; L1a, L1b, L2) and `app/` (binary
`FlatOut2Recomp-Launcher`; L0, then L3). Only the integrator edits `Cargo.toml`, `Cargo.lock`, this file,
`core/Cargo.toml` and `core/src/lib.rs`. A package that needs a dependency asks the integrator with the crate, version,
licence and reason. Allowed licences: MIT, Apache-2.0, BSD-2/3-Clause, Zlib, Unicode-3.0 and, widened by the user on 2026-12-23 for the
GPUI tree, ISC, CC0-1.0 and MPL-2.0 (only for crates we do not modify; the notices carry the licence text and the
source location) and FTL for FreeType (chosen from `FTL OR GPL-2.0-or-later`). Anything else is a stop.
Every cargo call uses `--locked` and `working-directory: tools/fo2launcher`.

Modules and owners: `vdf detect paths space` L1a; `runner progress play flow` L1b; `feed download verify extract kits`
L2. `flow` (L1b) defines the traits `FeedSource`, `Downloader`, `KitVerifier`, `KitStore` and `BuildRunner` that L2 and
L1b implement; L1b freezes them in its first commit and tells the integrator.

## Data directories (docs/launcher.md "Where things live", directory name `fo2recomp`)
Settings and log in the config dir; `kits/`, `work/`, `install/` in the data dir; `downloads/` in the cache dir
(Linux: XDG, Windows: `%APPDATA%` and `%LOCALAPPDATA%`). `--data-dir <dir>` puts everything under one root for tests
and the gate.

## Builder command lines
- Linux: `<python> -I <kit>/tools/release/fo2build.py --game <g> --work <w> --out <o> --stop-file <s>`, where
  `<python>` is the interpreter that `--self-check` verified (system `python3`, or the one the settings name).
- Windows: `<kit>\tools\python\python.exe -I <kit>\tools\release\fo2build.py ...`.
- Judging a game folder: the same with `--game <g> --check-game`.
- Progress lines on stdout: `[fo2build] <stage> <percent|-> <message>` (`fo2build.py:78-83`); a `-` line is a heartbeat.
  Exit codes: 0 done, 1 failed (the last `failed - ...` line says why), 130 stopped.

## Stop protocol
A unique `<work>/state/stop-<pid>-<unix time>` per invocation, checked not to exist, passed as `--stop-file`. Cancel
writes it, waits 20 s, then kills the whole process tree (Windows: a Job Object with kill-on-close, the child created
suspended, assigned, then resumed). The launcher never deletes a stop file the builder is still reading.

## Play
The install's exe (`<out>/fo2.x86_64` on Linux, `<out>\FlatOut2.exe` on Windows), working directory `<out>`, no
arguments, the launcher's environment.

## Free space
Sizes in bytes; when work and install are on the same filesystem the needs are summed. Constants are provisional
(8 GiB work, 4 GiB install) until the gate's peaks exist.

## Kit identity and store
- `kits/<git_commit>-<platform>/`, `git_commit` = 40 lowercase hex, equal to the commit the resolved release tag names
  (a nightly tag's short SHA is a prefix; for a stable tag, the commit from the API's tag object). `kit_version` is 1.
- `active` is a file naming the active kit, written through `active.tmp` and a rename.
- One lock file held across install, activate and cleanup. Staging in `kits/.staging-<random>/`, same filesystem,
  created exclusively. An already verified kit of the same identity is reused. After a failed or cancelled build
  `active` returns to the previous kit. An interrupted activation is repaired at the next start from `active` plus
  `active.tmp`. Only `kits/.staging-*` directories this process created are ever deleted; an existing kit or a folder
  the user chose is never deleted. Keep one previous kit.

## Feed and channels
Repository `owner/name` is a compile-time constant. `stable`: newest non-prerelease whose tag matches
`^v[0-9]+\.[0-9]+\.[0-9]+$`. `nightly`: newest published prerelease whose tag matches
`^nightly-[0-9]{8}-[0-9a-f]{7,40}$`. Default: stable if one exists, else nightly; the UI always shows which. Anonymous
GitHub API with the User-Agent `FlatOut2Recomp-Launcher/<version>`, ETag caching, nothing about the user.

## Flow
`resolve -> download -> verify -> activate -> check-game -> build -> ready`. First-run order: detection fills the
candidate list, then the kit is downloaded and verified, then `--check-game` judges the chosen folder (before a kit
exists the folder shows "not checked yet"). Events go to the UI.

## Headless command line of the app (no window)
`--version`; `--self-check` (paths, prerequisites, no network; Linux: python3 version and `import capstone, pefile`
under `-I`, `clang`, `clang++`, the Vulkan loader); `--licenses` (the embedded notices);
`--headless-install --channel <stable|nightly> [--release <tag>] --game <dir> [--data-dir <dir>]` exits 0 or 1 with
progress on stdout; `--smoke-window` (L0: open the real window, wait for the first presented frame, exit 0).
