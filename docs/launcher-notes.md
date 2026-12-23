# The Rust launcher: notes of the packages (round 5)

Parity lists, test names and open points of the packages that ported the C++ launcher and added the kit download. Kept as written by the packages.

## NOTES-L1a: detection, paths, free space, prerequisites

Port of `launcher/src/{detect,paths,space}.cpp` to `tools/fo2launcher/core/src/{vdf,detect,paths,space}.rs`.

## Parity list (C++ test -> Rust tests), for LX

`launcher/tests/host_test.cpp` has four cases for these modules (plus `test_real_registry`, Windows only).

| C++ (`host_test.cpp`) | Rust twin(s) |
|---|---|
| `test_vdf` | `detect_vdf.rs`: `vdf_modern_and_old_formats`, `vdf_malformed_input_never_crashes`, `vdf_depth_limit_and_tree_shape`, `vdf_appmanifest_install_dir` |
| `test_linux_roots` | `detect_linux.rs`: `linux_roots_find_each_folder_once`, `linux_xdg_data_home_elsewhere`, `linux_flatpak_steam_and_installdir_escape`, `linux_nothing_there_no_home_unreadable_list` |
| `test_windows_logic` | `detect_windows.rs`: `windows_logic_with_a_fake_registry` |
| `test_real_registry` (Windows) | **No twin.** std cannot create registry keys. `empty_registry_holds_nothing` runs the real class on a missing key (Windows: `WindowsRegistry`, elsewhere the empty one). See open points. |
| `test_space` | `detect_space.rs`: `space_format_bytes`, `space_two_volumes`, `space_one_volume_adds_the_needs`, `space_unknown_ids_and_unreadable_space`, `space_real_probe` |

`paths.cpp` had no case in `host_test.cpp`; new tests in `detect_paths.rs` (`dirs_*`, `builder_and_kit_discovery`,
`settings_round_trip`, `argv_and_args`, `stop_file_is_unique_and_absent`, `plausible_and_overlap`,
`launch_game_runs_in_out_dir`). The prerequisites are new: `detect_prereq.rs`.

The VDF fixtures are real files under `core/tests/fixtures/detect/`; the game trees are built in a `tempfile` dir
(they need non-ASCII names and a symlink). No game data is involved (a dummy `FlatOut2.exe` holds `x`).

## API notes (changes against the C++ signatures)
- `vdf`: `parse_vdf(&str) -> (VdfNode, well_formed)`, `parse_vdf_bytes(&[u8])`; `steam_library_paths` and
  `steam_install_dir` take bytes (a file that is not UTF-8 is read as far as it makes sense).
- `paths`: `Dirs { config, data, cache }` with `Dirs::system()`, `Dirs::from_env(env_fn, windows)` and
  `Dirs::under_root(root)` for `--data-dir` (`<root>/{config,data,cache}`); `kits_dir()`, `work_dir()`,
  `install_dir()`, `downloads_dir()`, `settings_file()`. The cache dir on Windows is `%LOCALAPPDATA%\fo2recomp\cache`
  (downloads in `...\cache\downloads`; `docs/launcher.md` says `...\fo2recomp\downloads`: the integrator decides).
  `default_settings(&Dirs, builder_hint)`, `load_settings(&Dirs, &mut Settings)`, `save_settings(&Dirs, &Settings)`.
  `find_builder(start)` takes a folder; `find_builder_near_exe()` starts at the executable.
  `new_stop_file(work) -> Result<String, String>`, `launch_game(out, Option<exe_name>) -> Result<(), String>`.
- `detect`: `Registry` trait, `EmptyRegistry`, `make_system_registry()`, `DetectEnv<'a>` (registry is
  `Option<&dyn Registry>`), `detect_games`, `has_flatout2_exe`.
- `space`: `SpaceProbe` trait, `check_free_space(work, install, need_work, need_install, &dyn SpaceProbe)`,
  `system_space_probe()`. Free bytes on Linux come from `df -Pk` (no libc crate); on Windows from
  `GetDiskFreeSpaceExW`; the Linux volume id is the device number (`MetadataExt::dev`).
- Prerequisites live in `detect.rs`, to avoid a new module (lib.rs is the integrator's):
  `check_prerequisites(interpreter, windows, &dyn SystemProbe) -> Vec<String>` (one plain sentence per missing item,
  empty = fine). `RealSystem` is the real probe: the app's `--self-check` calls
  `check_prerequisites(&settings.interpreter, cfg!(windows), &RealSystem)` and hands the **same** interpreter string to
  the runner. Checked: the interpreter starts and is >= `MIN_PYTHON` (3.8: `fo2build.py` uses `unlink(missing_ok=True)`,
  nothing in it needs newer); `python3 -I -c "import capstone, pefile"` (if it fails, each module is tried alone to
  name the missing package); `clang` and `clang++` on `PATH`; `libvulkan.so.1` via `ldconfig -p`, then
  `LD_LIBRARY_PATH` and the standard library folders. Windows: nothing beyond the kit.

## Windows registry
`detect::winreg` (`cfg(windows)`) declares `RegOpenKeyExW`, `RegQueryValueExW`, `RegEnumKeyExW`, `RegCloseKey` itself
(`#[link(name = "advapi32")]`) and `space` declares `GetDiskFreeSpaceExW`: std only, no `winreg`/`windows-sys`.
**This code has not been compiled or run here**: the target `x86_64-pc-windows-gnu` is not installed in this checkout.
Please run `cargo check --target x86_64-pc-windows-gnu` (and the tests under Wine) before the merge.

## Open points for the integrator
- No new crate is needed.
- Windows `volume_id` returns the lower-cased drive/UNC prefix (like the C++ one).

## NOTES-L1b: runner, progress, Play, flow, headless install

Owner files: `core/src/{runner,progress,play,flow}.rs`, `core/tests/runner_run.rs`, `core/tests/runner_flow.rs`,
`core/tests/fake_builder.py` (copy of `launcher/tests/fake_builder.py` plus scenarios `tree` and `orphan`).

## Frozen traits (first commit 957b2e6, for L2)
`FeedSource::resolve`, `Downloader::download`, `KitVerifier::{needed_assets, verify_and_extract}`,
`KitStore::{repair, find, downloads_dir, new_staging, discard_staging, activate, activate_existing, rollback}`,
`BuildRunner::{check_game, build}` (real: `runner::ProcessBuildRunner`). All synchronous; cancellation is a
`CancelToken` polled by the implementation (at least every 250 ms), progress goes through `&mut dyn FnMut`.
Shared data types (`Release`, `Asset`, `KitId`, `KitHandle`, `Staging`, `ReleaseRequest`, `FlowError`/`ErrorKind`)
are in `flow.rs`. `KitVerifier::needed_assets` tells `Flow` which release assets to download.

## Runner semantics worth documenting (docs/launcher.md "Cancellation")
- stdout reader thread; lines reach the callback on the caller's thread. stderr is appended to a log file or discarded.
- Cancel: write the stop file, wait `cancel_grace` (20 s), kill the tree. A second Cancel (`kill` token) kills at once.
  Without a stop file (`--check-game`): SIGTERM on Linux, immediate kill on Windows (as in the C++ launcher).
- Windows: the child is created `CREATE_SUSPENDED`, put into a Job Object with `KILL_ON_JOB_CLOSE`, then its main
  thread is resumed (Toolhelp thread snapshot + `ResumeThread`). The job closes after every run, so leftovers die.
  kernel32 is declared by hand (no new crate). NOT run natively here: `cargo clippy --all-targets --target
  x86_64-pc-windows-gnu` is clean; the Wine/native run is the integrator's.
- Linux: the builder leads its own process group; a forced kill is SIGKILL to the group. Limit (tested, asserted in
  `detached_grandchild_documented_limit`): a tool in its own session (`fo2build.py:338`) survives.
- Bounded waits: after the builder exits the reader gets 1.5 s to drain; a detached grandchild holding the pipe
  leaves the reader thread to end by itself (it leaks until the grandchild dies).
- The stop file name is `stop-<pid>-<unix time + per-process counter>`, so two invocations of one process never share
  a name even within a second (the C++ version could repeat a name once the old file was removed).

## Not ported on purpose
`Settings`, `config_dir`, `data_dir`, `find_builder`, `load/save_settings`, `game_folder_plausible`, `paths_overlap`
(L1a's `paths`). The argv builder is `runner::builder_argv`; `new_stop_file` lives in `runner` (it is the protocol).
`Runner::update()` polling is replaced by the blocking `runner::run` (the app runs it on a worker thread).

## Parity list (C++ test -> Rust twin)
`runner_test.cpp`:
| C++ | Rust (`core/tests/runner_run.rs` unless noted) |
|---|---|
| `test_ok` | `normal_run` |
| `test_check` | `check_game_verdicts` |
| `test_fail_and_crash` | `exit_codes_0_1_and_other` |
| `test_noisy` | `noisy_output_partial_line_and_crlf` |
| `test_cancel` | `cancel_without_stop_file` |
| `test_forced` | `stubborn_builder_is_killed_after_the_grace_period`, `second_cancel_kills_at_once` |
| `test_stop_file` | `cancel_writes_the_stop_file_and_only_that` (also: unique names; slow/stubborn via the other tests) |
| `test_stop_file_exists_at_start` | `stop_file_exists_at_start`, `immediate_cancel_before_the_first_line` |
| `test_args_stop_file` | covered by `ProcessBuildRunner::build` in `process_build_runner_check_and_build` (argv with `--stop-file`) |
| `test_play` | `play::tests::{missing_game_is_a_plain_error, starts_in_out_without_arguments}` |
| `test_spawn_failure` | `spawn_failure_is_an_error` |
| `test_argv` | `spaces_and_non_ascii_reach_the_child_as_single_arguments` |
| `test_paths` | L1a (`paths`) |
New (plan L1b): `silent_tool_neither_hangs_nor_invents_lines`, `silent_tool_cancel_is_bounded`,
`forced_kill_takes_the_whole_tree`, `detached_grandchild_documented_limit`, `lines_arrive_on_the_callers_thread_in_order`.

`progress_test.cpp` -> `progress::tests`: `valid_lines`, `heartbeats`, `failed`, `garbage`, `split_reads`, `crlf`,
`missing_final_newline`, `endless_line`; new: `tracker_stages_and_results`, `tracker_failed_and_check`.

Flow (new, `core/tests/runner_flow.rs`, all against fakes): happy path order, kit reuse, failed verification discards
staging, rejected game folder keeps the kit, failed build rolls back, cancelled build, cancel before a step / during
download, bad feed data (commit, asset names), build without the game, headless arguments, headless output and exit codes.

## Headless install
`flow::parse_headless_args(&args)` and `flow::headless_install(&flow, &cfg, &cancel, &mut stdout) -> exit code`.
The app builds `Flow` from L2's real implementations, `ProcessBuildRunner::default()` and the `--data-dir` layout
(`HeadlessArgs.data_dir`), builds `FlowConfig` (platform string, game, work, out), and calls it. Output lines start with
`[launcher] `.

## Open
- Windows path untested natively (see above): the `windows` job and Wine are the check.
- `FlowConfig.platform` string (`linux-x64`, `win-x64`) must agree with L2's kit names; the integrator to confirm.

## L2: kit discovery, download, verification and activation

The crate request was approved in `e7b9906`. The kit modules implement L1b's frozen
`FeedSource`, `Downloader`, `KitVerifier` and `KitStore`. L3 can use
`kits::run_kit_flow` with a `GitHubFeed`, a fresh `DiskKitStore` for each run, and
the runner. Reuse the feed across runs to keep its ETags. The wrapper finalizes
the store before `Finished`; callers that assemble the lower-level `Flow`
directly must call `DiskKitStore::finish` with its terminal state.

The download cache is scoped to the tag and to the resolved asset identities.
Partials for a changed release or asset are never resumed into the new download.
The store keeps one previous kit pointer. It never removes an installed kit
directory, including one no longer named by either pointer.

## Rule → test

All HTTP fixtures use `std::net::TcpListener` on TCP loopback, with canned
responses. Unit tests are in the relevant modules unless a test file is given.

| Rule | Test |
|---|---|
| Anonymous GitHub feed, pagination, newest published stable, skip drafts and malformed or wrong-channel tags, annotated stable tag resolves to its exact commit | `pages_filters_and_resolves_annotated_stable_tag` |
| Newest matching nightly, automatic fallback, ETag/304, rate-limit reset | `nightly_fallback_etag_and_rate_limit` |
| Explicit channel/tag mismatch, nightly short tag must prefix the resolved commit, duplicate release assets rejected | `explicit_tag_rejects_mismatch_and_duplicate_assets` |
| Generic User-Agent, exact Range resume, invalid Content-Range refused without discarding the partial | `resumes_after_disconnect_and_requires_the_correct_range` |
| Server ignores Range: start at zero | `server_ignoring_range_restarts_file` |
| Changed asset identity: do not mix in the old partial | `changed_asset_identity_does_not_resume_old_bytes` |
| HTTPS-only agent on production routes and a five-redirect limit | `production_agent_rejects_plain_http_and_limits_redirects`. ureq checks HTTPS on each redirected URI as well as on the initial URI. |
| Independent hard download cap, listed asset size enforcement, unsuccessful download does not publish its destination | `response_size_and_hard_cap_are_independent` |
| Cancel during a blocked HTTP response | `cancellation_returns_during_a_blocked_download` |
| Strict SHA256SUMS syntax and unique keys, both hashes, missing assets and duplicate asset names | `kit_verify::checksum_lines_names_and_both_download_hashes_are_strict` |
| TAR files, directories, symlinks, hard links, devices, FIFOs, sparse and unknown entries | `tar_rejects_symlink_hardlink_devices_fifo_and_unknown_types`, `tar_rejects_file_dir_duplicate_casefold_and_unicode_collisions`, `kit_verify::verifies_synthetic_linux_tar_zst_and_windows_deflate_zip` |
| ZIP raw paths, duplicate names, Unix link/special mode, local-only link metadata | `zip_rejects_duplicate_names_paths_and_nonregular_unix_modes`, `zip_rejects_unsupported_link_extra_fields_in_local_headers` |
| Absolute paths and `..`; drive letters, UNC, ADS, reserved Windows names, trailing dot/space, dot and repeated separators, invalid UTF-8 | `tar_rejects_nonportable_paths_and_path_aliases` |
| Duplicate names, case fold and Unicode normalization collisions, parent and file/directory conflicts | `tar_rejects_file_dir_duplicate_casefold_and_unicode_collisions`, `zip_rejects_duplicate_names_paths_and_nonregular_unix_modes` |
| Per-entry size, total size, entry count and compression ratio bounds | `archive_entry_total_count_and_compression_ratio_limits` |
| TAR local PAX path metadata, single bounded Zstandard frame and no uninspected tail | `bounded_pax_paths_and_zstandard_tail_are_checked` |
| Apply only `0755` and `0644`; no setuid, setgid, sticky or world-write bits on files | `archive_modes_are_only_0755_or_0644` (Unix permissions; not a Windows rule) |
| Version 1, exact platform and commit, no dry run, no duplicates or unsafe manifest paths | `kit_verify::manifest_version_platform_commit_dry_run_and_unique_paths_checked` |
| Byte-identical embedded manifest, no missing/unlisted/changed files | `kit_verify::payload_matches_external_manifest_byte_for_byte_and_has_only_hashed_files` |
| Exclusive staging on the kit filesystem; unowned staging never deleted | `kit_store::failed_first_activation_and_unowned_staging` |
| Staging replaced with a symlink or junction: do not follow or delete it | `kit_store::symlink_planted_at_staging_path_is_never_followed_or_removed` |
| Store lock contended between two processes and released when the old owner dies | `kit_store::two_processes_race_for_the_store_lock` |
| Idempotent existing kit, rollback on failure/cancel, previous kit retained, corrupted cached kit refused | `kit_store::idempotent_activation_and_rollback_keep_verified_directories` |
| Process killed after the real `active.tmp` write and before its rename, repair active and clear pending on reopen | `killed_between_pointer_renames_repairs_active_and_clears_the_journal` |
| Real Windows ZIP and Linux TAR.ZST, including extracted `tools/release/fo2build.py` | `kit_verify::real_downloaded_kit_tar_zst_and_zip` (opt-in) |

## Published kit check

The integration test needs a directory containing `SHA256SUMS`, both archives,
and both external manifests. Set `FO2_REAL_KIT_COMMIT` to the tag's resolved
40-character commit for an independent identity comparison. Without it, the
test checks both packages against the commit declared by the Linux manifest.

From `tools/fo2launcher`:

```sh
FO2_REAL_KIT_DIR=/path/to/nightly FO2_REAL_KIT_COMMIT=<commit> \
  cargo test --locked -p fo2launcher-core --test kit_verify real_downloaded_kit_tar_zst_and_zip
```

For Wine, set `FO2_REAL_KIT_DIR` to the Wine path and run
`bash ci/wine-test.sh --test kit_verify real_downloaded_kit_tar_zst_and_zip`.
The published assets were not fetched in L2.

## L3 — launcher UI

The GPUI window follows the first-run flow: choose a game folder, choose a
channel and optional release tag, download or reuse a verified kit, check the
game, build it, then Play. Browse expands the detected Steam/GOG and other
installations alongside the editable path. Automatic prefers stable and reports
the nightly fallback. The release choice is resolved when the player starts the
operation. The active kit is shown by its on-disk ID.

The UI consumes `flow::Event`s from `kits::run_kit_flow`. Detection, settings
I/O, the kit/build flow, logs and Play run off the UI thread. The window shows
the current asset and progress, the builder's game-folder verdict, build stage
and heartbeat, and the builder's `failed - …` line. The runner receives a
cooperative Cancel followed by an optional Force stop. When a run is in
progress, closing asks for confirmation and waits for the terminal flow
result before removing the window.

Play uses `core::play`; startup can also find a prior install by its builder
install record and executable, so playing it does not depend on the release
feed. Settings shows the config, kit, download and builder log locations and
lets the player save alternate work and install folders. Licences displays the
embedded notices and lets the player copy the full text. The launcher heading
is project-made text under the repo's MIT licence, using the system font.

## Verification

- Debug `cargo build --locked --workspace`, `cargo test --locked --workspace`
  (102 passed, two subprocess fixtures ignored) and
  `cargo clippy --locked --workspace --all-targets -- -D warnings` passed with
  Rust 1.100.0. The five view-model tests cover release fallback and reuse,
  unchecked folders and verdicts, download sizing, build heartbeat and failure
  text, cancellation, and readiness after the terminal event.
- `python3 -I tools/fo2launcher/notices.py --check` passed (502 registry crate
  versions). `--version`, byte-identical `--licenses`, `--self-check` with the
  configured virtualenv interpreter, and the invalid-channel
  `--headless-install` path were checked.
- The debug `--smoke-window` passed under Xvfb/llvmpipe with actual framebuffer
  evidence. The regular app ran for five seconds on the local Wayland display
  without exiting; that compositor did not acknowledge a smoke-test frame.
  The normal window also rendered and accepted input under Xvfb: a synthetic
  GOG installation appeared under Browse, typing a folder picked it up and
  saved it, a missing interpreter produced an inline error, and Licences
  displayed the notices. Play launched a game-free fixture in its install
  directory.

## Integration

No dependency or frozen interface change. GPUI's offline test platform is
unavailable (`gpui_bench_metrics` was not cached), so the automated UI tests
exercise the view-model without a window. The existing core interface delivers
the verdict at the end of `--check-game`; the UI shows a checking status while
it runs. The real nightly `--headless-install` and native Windows acceptance
remain integrator checks.
