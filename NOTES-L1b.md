# NOTES-L1b: runner, progress, Play, flow, headless install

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
