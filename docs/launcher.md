# The launcher (design, round 3)

Status: design note, the parser (`fo2/progress.h`), a UI-free runner and a first window. `launcher/` is a CMake project
of its own (not part of the root project, its presets, CI or the release kit): `fo2/runner.h` (child process, reader
thread, state machine idle/checking/building/cancelling/done/failed, cancel then forced kill), `fo2/paths.h` (default
folders, settings, interpreter and builder lookup, argv construction) and `src/gui_main.cpp` (SDL3 + Dear ImGui window:
game folder with `--check-game` verdict, work/install folders, Build/Cancel, stage list, progress bar, heartbeat, log
view, result, Play). Tests: `progress_test`, `runner_test` (a fake builder, `tests/fake_builder.py`, started through the
same code path) and a headless window smoke run (`fo2_launcher --frames N --driver offscreen`). The code is portable
(SDL and std only); the Windows build compiles and links with llvm-mingw but has never been run. There is no download
and no detection code yet. Nothing is downloaded while publication is blocked (`docs/release.md`, "Open licence
questions").

The launcher's job: a player downloads one small program, picks their own FlatOut 2, and gets a game that is built on
their PC from a game-free kit, kept up to date. It is Rust with GPUI: a single exe on Windows, an AppImage
on Linux. It does none of the heavy work itself; the builder (`tools/release/fo2build.py`) does.

## Screens

1. **Game folder.** A list of detected installs (Steam, GOG, below), a text field and a button that opens
   `SDL_ShowOpenFolderDialog`. The choice is remembered in the launcher's settings file.
2. **Version check.** Runs the builder with `--game <folder> --check-game` and shows its message exactly as it is: the
   `validate` lines while it runs, the `failed` line (and nothing invented around it) when it refuses. A wrong
   `FlatOut2.exe` (anything but 2.1.0.9, MD5 `1f8cae2b47276ca134750ba438aa35ca`), a missing `d3dx9_30.dll` or an
   incomplete archive set stop here, before any build.
3. **Release.** An optional tag (`vX.Y.Z`); by default the newest published release. Shows which kit version is active
   and which was last resolved. There are no channels. Downloading is described below.
4. **Build.** Runs the builder with `--game`, `--out`, `--work` and `--jobs`. A progress bar for the current stage
   (the `<percent>` field), the stage list (`validate`, `lift`, `compile`, `archive`, `install`), the last message, a
   "running for N s" label from heartbeats, a Cancel button and a link to `<work>/logs`. The lift takes long and
   compiles for a long time; the bar and the heartbeat are the only signs of life, so both are always shown.
5. **Play.** Starts the installed game from `--out` (Linux `fo2.x86_64`, Windows `FlatOut2.exe`) as a plain child
   process, working directory the install folder. The launcher can stay open or exit (a setting).
6. **Update.** When a newer published release exists, the Build screen offers "Update": download, verify and switch
   (below), then build again. The builder's keys decide what is redone: an unchanged lift is reused, so most updates
   only recompile.

Errors are shown in the screen they happen in with the builder's own words. The launcher never shows a stack trace of
the builder; stderr goes to the launcher's own log.

## The builder as a child process

The launcher runs the builder with SDL3's process API, never through a shell:

- `SDL_CreateProcessWithProperties` with `SDL_PROP_PROCESS_CREATE_ARGS_POINTER` (an argv array, no quoting problems on
  paths with spaces or non-ASCII characters), `SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER = SDL_PROCESS_STDIO_APP` (a pipe
  the launcher reads), stdin `SDL_PROCESS_STDIO_NULL`, and stderr redirected into a launcher log file
  (`SDL_PROCESS_STDIO_REDIRECT`) or merged to stdout only if the log file is not possible. (Exact property names are
  to be confirmed against the SDL3 version of the kit when the code is written.)
- Interpreter: Windows `tools/python/python.exe` of the active kit, Linux the system `python3` that has capstone and
  pefile. Always `-I`, then `<kit>/tools/release/fo2build.py`. The launcher checks the interpreter first
  (`python3 -I -c "import capstone, pefile"`) and says so in plain words when it is missing, before the builder fails
  half-way.
- A reader thread reads the pipe in chunks of any size (`SDL_ReadProcess` or `SDL_GetProcessOutput`) and feeds
  `fo2::LineParser`. The parser sends complete lines to a queue that the UI thread drains once per frame. The pipe
  must always be drained: a full pipe would stall the builder.
- The builder's interface is exactly this and nothing else:
  - stdout lines `[fo2build] <stage> <percent|-> <message>`, flushed one at a time. Stages `validate`, `lift`,
    `compile`, `archive`, `install`, then `done` (exit code 0); `plan` (dry run); `failed` (message, exit code 1 or 130).
  - A `-` line whose message ends in `(running, N s)` is a heartbeat, every 30 s of a long step. The launcher treats
    a missing heartbeat as "unknown", not as a failure: it shows "no news for N s" after a few minutes and keeps
    waiting for the exit.
  - The launcher decides success and failure by the **exit code**: 0 success, 1 a problem the player can act on (the
    `failed` line carries the reason), 130 interrupted. The `failed` and `done` lines are for display. A process that
    ends without either line (a crash, a kill) is "the builder stopped unexpectedly" with its exit code and a link to
    the logs.
  - Lines that do not parse (tool noise, a message from a newer builder) are ignored for the bar and kept for the
    log view. A newer builder's unknown stage names are shown as they are, without a bar.
- The parser's assumptions are tested in `launcher/tests/progress_test.cpp`: percent is `-` or 0..100, the message
  may be empty, CRLF and LF both end a line, a last line may lack its newline, and a line can arrive in any number of
  pieces.

## Cancellation: four parts

The builder cannot promise more than this, and the launcher says no more than this to the player.

1. **Cooperative.** The launcher asks the builder to stop with `SDL_KillProcess(process, false)`: on Linux that is
   `SIGTERM`, which the builder turns into the same stop as Ctrl+C. The builder stops its tools, prints
   `failed - interrupted; run again to resume` and exits 130. The UI shows "Stopping...". On Windows SDL's soft stop is
   a console control event, which needs the builder in its own process group. **Gap:** `fo2build.py` installs a handler
   for `SIGTERM` only; whether a Windows control event reaches it as `KeyboardInterrupt` (Ctrl+C) or ends it at once
   (Ctrl+Break, no `SIGBREAK` handler) has not been run on a real Windows machine (`docs/release.md`, "Not covered").
   Until it is, a Windows cancel may behave as part 2: the Job Object (part 3) still removes the tools.
2. **Forced.** If the builder has not exited after a timeout (suggested 20 s, to be tuned), the launcher kills it
   (`SDL_KillProcess(process, true)`). No exit code or final line is guaranteed. The UI says "Stopped without a clean
   exit".
3. **Process-tree cleanup.** Tools (Ninja, compilers, the lift scripts) are the builder's children. On Windows each tool
   runs in a Job Object with `KILL_ON_JOB_CLOSE`, so a killed builder takes the tree with it. On Linux each tool is
   started in a session of its own (`start_new_session`) and the builder stops it on SIGINT/SIGTERM. **Gap:** after a
   forced kill (`SIGKILL` cannot be handled) those tools are not in the builder's group, so the launcher cannot reach
   them with one `kill(-pgid)`, and nothing today makes them die with the builder. Options for a builder change
   (not part of this package): `PR_SET_PDEATHSIG` on the tools, or the builder recording each tool's group in
   `<work>/state/` so the launcher (or the next run) can stop strays. Until then, before a new build starts the
   builder's lock (`<work>/state/lock`) decides whether an old run is really gone, and a stray tool writing into the
   work folder is possible after a forced kill; the launcher says so and waits or offers "Clean build".
4. **Recovery.** Nothing is cleaned up on cancel. The next run resumes from the last completion marker (per-step markers
   in the lift, a completion record per stage); the key decides whether a stage's old output counts. A forced kill may
   leave the current step to be redone from its start. The launcher never deletes the work folder as a recovery action;
   "Clean build" is an explicit button that deletes `<work>` after confirming.

Closing the launcher window during a build is a cancel and follows the same path (the player is asked first).

## Where things live

Per user, outside the kit and outside the game folder. The builder refuses overlaps of the game folder with the work
folder or the install folder, so the defaults below must never land inside it.

| What | Linux | Windows |
|---|---|---|
| Launcher settings, log | `$XDG_CONFIG_HOME/fo2recomp/` (`~/.config/fo2recomp/`) | `%APPDATA%\fo2recomp\` |
| Kits (`kits/<kit-id>/`, plus `active`) | `$XDG_DATA_HOME/fo2recomp/kits/` | `%LOCALAPPDATA%\fo2recomp\kits\` |
| Work folder (`--work`, per kit-independent, holds the lift) | `$XDG_DATA_HOME/fo2recomp/work/` | `%LOCALAPPDATA%\fo2recomp\work\` |
| Install (`--out`) | `$XDG_DATA_HOME/fo2recomp/install/` | `%LOCALAPPDATA%\fo2recomp\install\` |
| Downloads in progress | `$XDG_CACHE_HOME/fo2recomp/downloads/` | `%LOCALAPPDATA%\fo2recomp\downloads\` |

- A kit directory is named by its `git_commit` and platform from the manifest, and is never modified after
  verification. Old kits are removed only after the new one has built successfully once (keep one previous).
- One work folder serves all kits: the builder's keys decide what of it is still valid, which is how an update reuses
  the lift. The work folder holds data derived from the player's game and must never be uploaded, attached to reports or
  put into a kit.
- The user may move any of these in the settings. The launcher passes `--work` explicitly (the builder's default
  `<kit>/work` would put game-derived files into the kit directory).
- The work folder needs several GB and the install more: the launcher checks free space before the build and says what
  is missing.

## Finding the game: Steam and GOG

The folder dialog is always available; detection only fills a list. Candidates are accepted only after the version check
(screen 2), so a wrong guess costs nothing.

Steam (app id 2990 is FlatOut 2, confirmed from Steam's public store page):
- Linux: Steam's root is `~/.steam/steam` or `~/.local/share/Steam` (also the Flatpak path
  `~/.var/app/com.valvesoftware.Steam/.local/share/Steam`). Read `steamapps/libraryfolders.vdf` for every library path;
  in each, `steamapps/appmanifest_<appid>.acf` has `installdir`; the game is in `steamapps/common/<installdir>`.
- Windows: registry `HKCU\Software\Valve\Steam` `SteamPath` (fallback
  `HKLM\SOFTWARE\WOW6432Node\Valve\Steam` `InstallPath`), then the same `libraryfolders.vdf` and `appmanifest`.
- VDF is a simple quoted key/value text format; a small tolerant parser is enough. Unknown or missing keys mean "not
  found", never an error.

GOG:
- Windows: `HKLM\SOFTWARE\WOW6432Node\GOG.com\Games\<gameId>` value `path` (the game id is to be looked up; GOG lists
  more than one id for editions, so enumerate the subkeys and check for `FlatOut2.exe` rather than hard-coding one).
- Linux: no registry. GOG's Linux installs and Heroic/Lutris/Wine prefixes: check common roots (`~/GOG Games/`,
  `~/Games/`, Heroic's `~/Games/Heroic/`, a Wine prefix's `drive_c/GOG Games/` and `drive_c/Program Files (x86)/GOG Galaxy/Games/`)
  for a folder containing `FlatOut2.exe`. Best effort; the dialog is the real answer.

Every candidate is only a folder path: the launcher reads nothing else from it before the builder's check, and sends
no information about the player's installs anywhere.

## Downloading and verifying a kit

Built in `fo2launcher-core`. Release layout 2 from `docs/release.md`: the player release `vX.Y.Z` holds the two launchers; its
`kit-<commit>` release holds per platform an archive (`fo2-kit-linux-x64.tar.zst` or `fo2-kit-win-x64.zip`), the
per-platform `manifest.json` (byte-identical to the one inside the archive), `SHA256SUMS` (it also covers the complete
archives and the two launchers) and `SHA256SUMS.minisig`. The launcher reads only published `vX.Y.Z` releases and their
`kit-<commit>`; drafts, prereleases other than the kit and any other layout are ignored (a named one is an error). It cannot
see drafts, so its update check against a fresh release is tested by `publish.sh` after publication, not by the gate.

1. **Find the release.** Query the GitHub releases API unauthenticated, within its rate limits (cache the answer; use
   `ETag`/`If-None-Match`; on a rate limit show the reset time and keep the active kit). Choose the newest published `vX.Y.Z`
   release (or the named tag). The request carries a generic User-Agent and no information about the
   user, the game or the installed kit beyond what the URL itself says.
2. **Download.** Fetch the archive, the per-platform manifest and `SHA256SUMS` from the release's asset URLs. Asset
   downloads are redirected to another host; the client follows redirects (HTTPS only, a bounded number, no downgrade
   to HTTP). An interrupted download is resumed with a `Range` request if the server accepts it (and the partial file
   still matches the release's identity), else restarted from zero. Files go to the downloads directory under a
   temporary name.
3. **Check the archive.** Verify `SHA256SUMS.minisig` over the downloaded bytes of `SHA256SUMS` against the public key
   compiled into the launcher (`tools/release/minisign.pub`, SLH-DSA; legacy signatures are refused). A missing or bad
   signature is a `Verify` error, never a fallback, and no hash is used before it verifies. Then compute the archive's
   SHA-256 and compare it with its line in `SHA256SUMS`. Only on a match
   unpack it into a **new, empty directory** next to the kits (not into an existing kit). The unpacker rejects absolute
   paths, `..` components, links that leave the root, device files and entries that would be written twice.
4. **Check the payload.** Compare the unpacked tree with `manifest.json`: `kit_version` is a version this launcher
   knows (currently 1), `platform` equals the running platform, `dry_run` is false, every listed file exists and has its
   SHA-256, there is no file that is not listed (except `manifest.json`), no path leaves the root, and the downloaded
   per-platform manifest is byte-identical to the one in the archive.
5. **Switch.** Only then make the new kit active, atomically (write `active.tmp`, then rename over `active`; the old kit
   directory stays untouched). On any failure the new directory is deleted, the old kit stays active, and the player sees
   which check failed.

What this does **not** protect against:
- A compromise of the signing key (held by the user only) or of the launcher you already run. A forged release cannot pass
  without the private key, but a signed old release is still valid.
- A compromised build pipeline before the user signs: the user signs after the gate has run against the drafts.
- Everything the kit does on the player's PC after it is verified: the builder runs the kit's Python, compilers and the
  game it builds. Verification says "this is what the project published", not "this is safe".
- Rollback: a validly signed older release is accepted if the API offers it; there is no signed freshness information.
  The launcher's self-update never downgrades.
- Plain HTTP interception is handled by requiring HTTPS; a TLS certificate problem is a hard error with no "continue
  anyway" button.

Signatures: one minisign 2 SLH-DSA key pair; the private key is the user's alone, the public key is committed and compiled
in (`core/src/sig.rs`, `minisign-verify` 0.3.2, MIT). The signing steps are in `docs/release.md`.

## The Rust launcher (round 5)

The launcher is Rust with [GPUI](https://gpui.rs) (`tools/fo2launcher/`, version pinned exactly, Rust 1.100.0). It replaces the
C++/SDL3/Dear ImGui launcher, which is removed. The logic lives in `fo2launcher-core` (no GUI dependency); `app/` is the window
and the headless command line.

- **Modules (`core`)**: detection (Steam VDF, GOG, Heroic, Lutris, Wine prefixes, the Windows registry behind a trait),
  paths, free space, the prerequisites check, the runner (stop file, reader thread, 20 s grace, tree kill: a Job Object on
  Windows), the progress parser, Play, the flow state machine, the releases feed (layout 2 only), the HTTPS download
  (redirects, `Range`, size caps, system TLS: OpenSSL on Linux, Schannel on Windows), strict verification and extraction
  (the rules of "Downloading and verifying a kit" are implemented, with structured entry inspection) and the kit store (lock,
  staging, activation, rollback, repair after an interruption).
- **Headless**: `--version`, `--licenses` (every crate's licence and the AppImage runtime's), `--self-check` (paths and
  prerequisites, no network), `--smoke-window`, and `--headless-install [--release <tag>] --game <dir> [--data-dir <dir>]` (download, verify, check the game, build),
  `--check-update` and `--self-update`. `--channel` anywhere is a usage error ("--channel was removed"). The gate does not
  use the launcher's feed.
- **Self-update** (opt-in, never forced): the newest published release is offered only when its commit is a verified
  descendant of the running commit (never a downgrade). `SHA256SUMS` and its signature are verified before the launcher's
  hash is read; the binary's hash, format and `--version` are checked, and again after staging. Linux writes beside
  `$APPIMAGE` and renames over it; Windows renames the running exe to `.old-*`, places the new one and deletes the backup at
  the next start; a journal recovers an interruption. An unwritable or unrecognised location only gets the release link. A
  restart passes `--updated-from`, which shows the previous commit and suppresses the check for that start.
- **Tests**: the core's tests run on Linux, on native Windows in `fo2launcher.yml`, and under Wine locally
  (`tools/fo2launcher/ci/wine-test.sh`, with `FO2_TEST_PYTHON` for the runner tests). The kit rules are tested with
  hostile archives built in the tests, and once against the real published kits (`FO2_REAL_KIT_DIR`).
- **Not covered**: the UI's automated tests use a view model only (GPUI's test platform could not be resolved offline); a
  Windows presentation check is missing (GPUI exposes no D3D11 presentation acknowledgment), so the Windows job checks the
  build, the imports, the tests and `--version` / `--self-check`; nothing has run on a real Windows PC.
- **Licences**: the notices are generated by `tools/fo2launcher/notices.py` and checked in CI. The user widened the set for
  GPUI's tree to ISC, CC0-1.0 and MPL-2.0 (unmodified crates) and FTL for FreeType. Open: the static MSVC CRT's
  redistribution terms (see `tools/fo2launcher/SPIKE.md`).
- **The details** of each package: [launcher-notes.md](launcher-notes.md); the decision record of the toolkit:
  `tools/fo2launcher/SPIKE.md`.

Deferred: the HD texture pack step, the Clean-build button,
a native test on a real Windows PC, the Linux supervisor that kills the tools when the builder dies (a forced kill of the
builder leaves tools running; the cooperative stop file is the real path). The builder is Python for now; stage 5 replaces
it with Rust, and the launcher would then call it as a library or keep the same line protocol.
