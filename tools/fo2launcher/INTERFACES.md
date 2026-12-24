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

## Release layout 2 (decided 2026-12-24; the contract between the release workflow (RL) and the launcher (LU))

| Release | Tag | Kind | Assets (exactly) |
|---|---|---|---|
| player, nightly | `nightly-YYYYMMDD-<12 hex>` | published prerelease | `FlatOut2Recomp-Launcher-x86_64.exe`, `FlatOut2Recomp-Launcher-x86_64.AppImage` |
| player, stable | `vX.Y.Z` | published release, latest | the same two files, byte-identical to the nightly's |
| kit | `kit-<40 lowercase hex>` (the full commit) | published prerelease, never latest | `fo2-kit-linux-x64.tar.zst`, `fo2-kit-win-x64.zip`, both `…-manifest.json`, both `…-LICENSES.txt`, `ffmpeg-<ver>.tar.xz`, `ffmpeg-{linux,win}-x64-config.txt`, `SHA256SUMS` (10 assets) |

- The kit release's `SHA256SUMS` has 11 lines (the 9 kit files and the two launchers) and is the one source of every
  hash. The player release has no `SHA256SUMS`. One kit release per commit; a nightly and the stable promoted from it share it.
- Publication order: the kit release first (draft, checked, published, checked through the public endpoint), then the
  player release. A launcher that sees a player release always finds its kit.
- **Layout 1** (v0.1.0 and the nightlies 2026-12-21 to 2026-12-23) has kits, manifests, LICENSES, FFmpeg and `SHA256SUMS`
  in the player release. Supported sets: (a) the 9 kit files and `SHA256SUMS`, no launchers; (b) the same plus the two
  launchers. Anything else, in either layout, is "unknown layout".
- `flow::Release`: `assets` are the kit's files (layout 1: the player release's; layout 2: the kit release's),
  `kit_release` is `Some("kit-<commit>")` in layout 2, `launcher_assets` the player release's launcher files,
  `page_url` the player release page. The kit's download cache stays keyed by the player tag.
- Error kinds: an unknown layout, a draft kit release or a kit tag at another commit is `Verify`; a 404 for the kit
  release is `Other` ("the kit for <tag> is not published yet").

## Self-update (LU)

- Own commit = the one `--version` prints; `unknown` or not 40 lowercase hex never offers an update.
- Offer only when `GET /compare/<own>...<C>` says `status == "ahead"` (both validated full SHAs, response ≤ 1 MiB); behind,
  diverged, identical, 404, unknown status or a malformed body is `NotNewer`; a rate limit or network error is `Unavailable`.
- The expected SHA-256 comes from the kit release's `SHA256SUMS` (layout 1: the player release's) before the download.
  Mandatory checks: SHA-256, magic bytes (ELF + `AI\x02` / `MZ` + PE machine 0x8664), and the candidate's `--version`
  printing exactly C (60 s; on Linux with `--appimage-extract-and-run` and `APPIMAGE`, `APPDIR`, `ARGV0`, `OWD` removed).
- Placement: Linux only for an AppImage (`$APPIMAGE` absolute, a regular file owned by the user, the file this process
  started from, a non-link parent that is the user's or not world-writable); Windows: `current_exe()` canonical, no
  reparse points. Preflight before any download; a failure is link-only (`https://github.com/<repo>/releases/tag/<tag>`
  built from the compile-time repository and the validated tag).
- `<data>/update.lock` is taken before anything beside the target is written; under it the target's identity is re-read
  (changed → `Stale`) and the file re-hashed. `<data>/update-journal.json` (atomic) names every file the updater may touch.
  Linux: exclusive temp file beside the target (0700), write, fsync, re-hash, chmod to the old mode masked 0755, rename
  over the target, fsync the directory. Windows: `<target>.new-<random>` (CREATE_NEW), write, re-hash, a free
  `<target>.old-<random>`, rename target to backup, rename new to target (3 × 500 ms retries), roll back on failure.
  An unrelated `.old`/`.new` file is never touched.
- Restart: the new file is started detached with the original arguments (earlier `--updated-from`, `--self-update`,
  `--check-update` removed) plus `--updated-from <old commit>`, which suppresses update discovery for that start; the
  old process exits normally. `recover_at_start` (journal-driven) runs at every start before the UI.
- Headless: `--check-update [--channel c] [--release <tag>] [--data-dir <dir>]` prints one line (`update: available <tag> <commit>`,
  `update: none (<reason>)`, `update: unavailable (<reason>)`) and exits 0; `--self-update [--channel c] [--data-dir <dir>]` does check,
  download, verify and placement without restarting (prints the new path or `link-only: <url>`; exit 0 when replaced or
  up to date, else 1); `--self-update --restart` also restarts. `--updated-from <commit>` is internal.
