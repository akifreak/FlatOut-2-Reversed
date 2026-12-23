# L3 — launcher UI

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
