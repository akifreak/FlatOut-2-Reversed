//! The state machine: resolve, download, verify, activate, check-game, build, ready.
//! Owner: L1b. The traits and types in this file are frozen in L1b's first commit (INTERFACES.md): L2 implements
//! `FeedSource`, `Downloader`, `KitVerifier` and `KitStore`; L1b implements `BuildRunner` (in `runner`) and `Flow`.
//!
//! Everything is synchronous and runs on the caller's thread (the app runs a flow on a worker thread). There is no
//! async runtime. Progress goes out through `&mut dyn FnMut` callbacks, cancellation comes in through a
//! [`CancelToken`] that implementations poll at least every 250 ms (and between blocking calls).

use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;

// ---------------------------------------------------------------------------------------------------------------
// Cancellation and errors
// ---------------------------------------------------------------------------------------------------------------

/// A cloneable cancellation flag. `cancel()` is idempotent and callable from any thread.
#[derive(Clone, Debug, Default)]
pub struct CancelToken(Arc<AtomicBool>);

impl CancelToken {
    pub fn new() -> Self {
        Self::default()
    }
    /// Ask whoever holds a clone of this token to stop.
    pub fn cancel(&self) {
        self.0.store(true, Ordering::SeqCst);
    }
    pub fn is_cancelled(&self) -> bool {
        self.0.load(Ordering::SeqCst)
    }
}

/// What kind of failure it was; the UI picks its wording from this and shows `message` verbatim.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ErrorKind {
    /// The user cancelled. Never shown as an error.
    Cancelled,
    /// The feed or the download could not be reached or answered wrongly.
    Network,
    /// A downloaded file failed a check (hash, manifest, archive rules). `message` names the failed check.
    Verify,
    /// The kit store failed (lock, staging, activation).
    Store,
    /// The builder reported a problem (exit code 1 with a `failed` line) or died unexpectedly.
    Build,
    /// The game folder was judged unusable by `--check-game`, or the installed game is missing.
    Game,
    /// Anything else (I/O, bad arguments).
    Other,
}

/// The one error type of the flow traits.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct FlowError {
    pub kind: ErrorKind,
    /// A plain sentence, for the user.
    pub message: String,
}

impl FlowError {
    pub fn new(kind: ErrorKind, message: impl Into<String>) -> Self {
        FlowError {
            kind,
            message: message.into(),
        }
    }
    pub fn cancelled() -> Self {
        Self::new(ErrorKind::Cancelled, "cancelled")
    }
}

impl std::fmt::Display for FlowError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str(&self.message)
    }
}

impl std::error::Error for FlowError {}

// ---------------------------------------------------------------------------------------------------------------
// Data shared with L2
// ---------------------------------------------------------------------------------------------------------------

/// The release channel (INTERFACES.md "Feed and channels").
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Channel {
    Stable,
    Nightly,
}

impl Channel {
    pub fn name(self) -> &'static str {
        match self {
            Channel::Stable => "stable",
            Channel::Nightly => "nightly",
        }
    }
    pub fn parse(text: &str) -> Option<Channel> {
        match text {
            "stable" => Some(Channel::Stable),
            "nightly" => Some(Channel::Nightly),
            _ => None,
        }
    }
}

/// What the user asked for: a channel, optionally pinned to one tag (`--release <tag>`).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ReleaseRequest {
    /// `None`: the default (stable if one exists, else nightly).
    pub channel: Option<Channel>,
    /// An exact tag; it must belong to `channel`'s tag pattern (and to one of the two patterns when `channel` is None).
    pub tag: Option<String>,
}

/// One downloadable file of a release.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Asset {
    pub name: String,
    pub url: String,
    /// Bytes as the API reported them; a hint for progress only, never a limit (L2 enforces its own hard limits).
    pub size: u64,
}

/// A resolved release (`FeedSource::resolve`).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Release {
    pub tag: String,
    /// The channel the release belongs to.
    pub channel: Channel,
    /// True when the request named no channel and stable did not exist, so nightly was used.
    pub fell_back: bool,
    /// 40 lowercase hex characters, equal to the commit the tag names (INTERFACES.md "Kit identity").
    pub git_commit: String,
    /// The kit's files: in layout 1 the player release's own assets, in layout 2 the assets of `kit-<commit>`.
    pub assets: Vec<Asset>,
    /// The `kit-<commit>` tag (layout 2), `None` for layout 1 (INTERFACES.md "Release layout 2").
    pub kit_release: Option<String>,
    /// The player release's launcher files (layout 2, and layout 1 set (b)); empty when it has none.
    pub launcher_assets: Vec<Asset>,
    /// The player release's page, for "download it yourself" links.
    pub page_url: String,
}

/// The identity of a kit: its directory is `kits/<git_commit>-<platform>/`.
#[derive(Clone, Debug, PartialEq, Eq, Hash)]
pub struct KitId {
    pub git_commit: String,
    /// The running platform as the kits name it (for example `linux-x64`, `win-x64`).
    pub platform: String,
}

impl KitId {
    /// The directory name inside `kits/`.
    pub fn dir_name(&self) -> String {
        format!("{}-{}", self.git_commit, self.platform)
    }
}

/// A kit on disk that has been verified and may be run.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct KitHandle {
    pub id: KitId,
    /// `<data>/kits/<git_commit>-<platform>`; the builder is `<root>/tools/release/fo2build.py`.
    pub root: PathBuf,
}

impl KitHandle {
    pub fn builder_script(&self) -> PathBuf {
        self.root.join("tools").join("release").join("fo2build.py")
    }
}

/// A fresh staging directory (`kits/.staging-<random>/`) that only this process may delete.
#[derive(Debug, PartialEq, Eq)]
pub struct Staging {
    pub path: PathBuf,
}

// ---------------------------------------------------------------------------------------------------------------
// The traits L2 implements
// ---------------------------------------------------------------------------------------------------------------

/// Reads the release feed. Network, ETag caching and paging are the implementation's business.
pub trait FeedSource {
    /// Resolve `request` to one release. With no explicit channel the implementation applies the default (stable if
    /// one exists, else nightly) and reports it through `Release::fell_back`. Errors: `Network`, or `Other` when the
    /// tag does not exist or does not match the channel's pattern.
    fn resolve(&self, request: &ReleaseRequest, cancel: &CancelToken)
        -> Result<Release, FlowError>;
}

/// Downloads one asset to a file. Implementations resume, check `Content-Range` and enforce hard size limits.
pub trait Downloader {
    /// Download `asset` to `dest` (the parent exists; a partial file from an earlier attempt may be there).
    /// `progress(bytes_done, bytes_total)` is called at least once per second while data flows; `bytes_total` is
    /// `None` when unknown. Must return `Err(FlowError::cancelled())` within 250 ms of the token being set.
    fn download(
        &self,
        asset: &Asset,
        dest: &Path,
        progress: &mut dyn FnMut(u64, Option<u64>),
        cancel: &CancelToken,
    ) -> Result<(), FlowError>;
}

/// Checks the downloaded files and unpacks the kit.
pub trait KitVerifier {
    /// The assets of `release` that the kit for `id` needs (its archive, its manifest, `SHA256SUMS`), in download
    /// order. `Flow` downloads exactly these. `Verify` error when one is missing from the release.
    fn needed_assets(&self, release: &Release, id: &KitId) -> Result<Vec<Asset>, FlowError>;
    /// `downloads` holds the files of `needed_assets`, named like the assets. Verify them per the plan (SHA256SUMS strictly parsed, archive
    /// and manifest hashes, safe extraction, `manifest.json` checks) and extract into `staging` (empty, exclusive).
    /// On `Err` the caller discards `staging`. The error's message names the failed check.
    fn verify_and_extract(
        &self,
        release: &Release,
        id: &KitId,
        downloads: &Path,
        staging: &Staging,
        cancel: &CancelToken,
    ) -> Result<(), FlowError>;
}

/// The kit store (`kits/`, `active`, the lock). All methods take the store's lock for their own duration.
pub trait KitStore {
    /// Repair an interrupted activation (`active` plus `active.tmp`). Called once, first, by `Flow::run`.
    fn repair(&self) -> Result<(), FlowError>;
    /// A verified kit of this identity that already exists (idempotent reuse), if any.
    fn find(&self, id: &KitId) -> Result<Option<KitHandle>, FlowError>;
    /// Where the download assets of this release go (`<cache>/downloads/<tag>/`); created.
    fn downloads_dir(&self, release: &Release) -> Result<PathBuf, FlowError>;
    /// Create an exclusive staging directory on the kits' filesystem.
    fn new_staging(&self, id: &KitId) -> Result<Staging, FlowError>;
    /// Delete a staging directory this process created (never anything else).
    fn discard_staging(&self, staging: Staging);
    /// Move the verified staging into `kits/<id>/`, make it the active kit, and keep the previous one. The
    /// previous active kit's identity is remembered for `rollback`.
    fn activate(&self, staging: Staging, id: &KitId) -> Result<KitHandle, FlowError>;
    /// Make an existing verified kit the active one (the reuse path).
    fn activate_existing(&self, id: &KitId) -> Result<KitHandle, FlowError>;
    /// After a failed or cancelled build: `active` returns to the kit that was active before `activate*`.
    fn rollback(&self) -> Result<(), FlowError>;
}

// ---------------------------------------------------------------------------------------------------------------
// The builder (implemented by L1b in `runner`; fakes in tests)
// ---------------------------------------------------------------------------------------------------------------

/// Every folder one build touches.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct BuildPaths {
    pub game: PathBuf,
    pub work: PathBuf,
    pub out: PathBuf,
}

/// How a builder run ended.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Outcome {
    /// Exit code 0.
    Success,
    /// Exit code 1: the `failed` line says why.
    Problem,
    /// Exit code 130: the builder stopped cleanly on request.
    Interrupted,
    /// Had to be killed after the cancel grace period.
    Forced,
    /// Any other exit, or the builder could not start.
    Unexpected,
}

/// The end of a builder run.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct RunResult {
    pub outcome: Outcome,
    pub exit_code: i32,
    /// The builder's own words (the `failed` or `done` line, or the last `validate` line of a check), else the
    /// launcher's description.
    pub message: String,
}

/// One line of builder progress, as the UI wants it.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct BuildProgress {
    pub stage: String,
    /// 0..=100 of the stage, `None` when the line had none.
    pub percent: Option<u8>,
    pub message: String,
    /// `Some(n)` for a heartbeat line `(running, n s)`.
    pub heartbeat_seconds: Option<u32>,
}

/// Runs the kit's builder. The real implementation is `runner::ProcessBuildRunner`.
pub trait BuildRunner {
    /// `fo2build.py --game <g> --check-game`; the verdict is `Success` (message: the builder's validate line) or
    /// `Problem` (message: its `failed` line).
    fn check_game(
        &self,
        kit: &KitHandle,
        game: &Path,
        cancel: &CancelToken,
    ) -> Result<RunResult, FlowError>;
    /// The full build. `on_progress` gets every parsed line; `cancel` triggers the stop file protocol. Returns
    /// `Err` only when the builder cannot be started at all; every ending of a started run is a `RunResult`.
    fn build(
        &self,
        kit: &KitHandle,
        paths: &BuildPaths,
        on_progress: &mut dyn FnMut(&BuildProgress),
        cancel: &CancelToken,
    ) -> Result<RunResult, FlowError>;
}

// ---------------------------------------------------------------------------------------------------------------
// Events and the state machine
// ---------------------------------------------------------------------------------------------------------------

/// The steps in order: resolve -> download -> verify -> activate -> check-game -> build -> ready.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Step {
    Resolve,
    Download,
    Verify,
    Activate,
    CheckGame,
    Build,
    Ready,
}

impl Step {
    pub fn name(self) -> &'static str {
        match self {
            Step::Resolve => "resolve",
            Step::Download => "download",
            Step::Verify => "verify",
            Step::Activate => "activate",
            Step::CheckGame => "check-game",
            Step::Build => "build",
            Step::Ready => "ready",
        }
    }
}

/// What the UI hears from a running flow.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Event {
    /// A step begins.
    StepStarted(Step),
    /// The feed answered. The UI always shows which channel is in use (`fell_back` says it was not asked for).
    Resolved {
        tag: String,
        channel: Channel,
        fell_back: bool,
    },
    /// The kit already existed and verified: download, verify and extract are skipped.
    KitReused { tag: String },
    /// Download progress of one asset.
    Downloading {
        asset: String,
        done: u64,
        total: Option<u64>,
    },
    /// The builder's `--check-game` verdict. `ok` false stops the flow with a `Game` error.
    GameChecked { ok: bool, message: String },
    /// One builder progress line.
    Build(BuildProgress),
    /// A step ended well.
    StepFinished(Step),
    /// The flow ended: `Ready` means the install exists and Play may start it.
    Finished(FlowState),
}

/// Where a flow stands. `Finished` is one of the last three.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum FlowState {
    Idle,
    Running(Step),
    Ready {
        exe: PathBuf,
    },
    Failed {
        step: Step,
        kind: ErrorKind,
        message: String,
    },
    Cancelled {
        step: Step,
    },
}

// ---------------------------------------------------------------------------------------------------------------
// The flow itself (L1b)
// ---------------------------------------------------------------------------------------------------------------

/// What one flow run needs to know.
#[derive(Clone, Debug)]
pub struct FlowConfig {
    pub request: ReleaseRequest,
    /// The running platform as the kits name it (`linux-x64`, `win-x64`).
    pub platform: String,
    /// The player's FlatOut 2 folder.
    pub game: PathBuf,
    pub work: PathBuf,
    pub out: PathBuf,
}

/// The collaborators of a flow, borrowed so that the app keeps ownership. In tests they are fakes.
pub struct Flow<'a> {
    pub feed: &'a dyn FeedSource,
    pub downloader: &'a dyn Downloader,
    pub verifier: &'a dyn KitVerifier,
    pub store: &'a dyn KitStore,
    pub runner: &'a dyn BuildRunner,
}

fn is_full_commit(text: &str) -> bool {
    text.len() == 40
        && text
            .bytes()
            .all(|c| c.is_ascii_digit() || (b'a'..=b'f').contains(&c))
}

/// An asset name becomes a file name in the downloads folder: no separators, no `..`.
fn is_plain_file_name(name: &str) -> bool {
    !name.is_empty() && name != "." && name != ".." && !name.contains(['/', '\\', ':', '\0'])
}

impl Flow<'_> {
    /// Run resolve -> download -> verify -> activate -> check-game -> build -> ready on this thread.
    /// Every event goes to `on_event`, the last one is `Event::Finished(state)`, and `state` is returned.
    ///
    /// * Cancelling (the token) ends the run with `FlowState::Cancelled`; during a build the builder gets the stop
    ///   file protocol first (`BuildRunner::build`).
    /// * A kit of the same identity that is already verified is reused: download, verify and extract are skipped.
    /// * After a failed or cancelled build (and a cancelled check-game) the store's `rollback` runs, so `active`
    ///   returns to the previous kit. A game folder that `--check-game` rejects does not roll back: the kit is fine.
    pub fn run(
        &self,
        cfg: &FlowConfig,
        on_event: &mut dyn FnMut(&Event),
        cancel: &CancelToken,
    ) -> FlowState {
        let mut step = Step::Resolve;
        let mut activated = false;
        let outcome = self.steps(cfg, on_event, cancel, &mut step, &mut activated);
        let state = match outcome {
            Ok(exe) => FlowState::Ready { exe },
            Err(error) => {
                let mut message = error.message.clone();
                let rollback = activated
                    && (step == Step::Build
                        || (step == Step::CheckGame && error.kind == ErrorKind::Cancelled));
                if rollback {
                    if let Err(e) = self.store.rollback() {
                        message = format!(
                            "{message} (and the previous kit could not be restored: {})",
                            e.message
                        );
                    }
                }
                if error.kind == ErrorKind::Cancelled {
                    FlowState::Cancelled { step }
                } else {
                    FlowState::Failed {
                        step,
                        kind: error.kind,
                        message,
                    }
                }
            }
        };
        on_event(&Event::Finished(state.clone()));
        state
    }

    fn steps(
        &self,
        cfg: &FlowConfig,
        on_event: &mut dyn FnMut(&Event),
        cancel: &CancelToken,
        step: &mut Step,
        activated: &mut bool,
    ) -> Result<PathBuf, FlowError> {
        fn begin(
            next: Step,
            step: &mut Step,
            cancel: &CancelToken,
            on_event: &mut dyn FnMut(&Event),
        ) -> Result<(), FlowError> {
            if cancel.is_cancelled() {
                return Err(FlowError::cancelled());
            }
            *step = next;
            on_event(&Event::StepStarted(next));
            Ok(())
        }

        self.store.repair()?;

        begin(Step::Resolve, step, cancel, on_event)?;
        let release = self.feed.resolve(&cfg.request, cancel)?;
        if !is_full_commit(&release.git_commit) {
            return Err(FlowError::new(
                ErrorKind::Verify,
                format!(
                    "The release {} names no valid commit (expected 40 lowercase hex characters).",
                    release.tag
                ),
            ));
        }
        on_event(&Event::Resolved {
            tag: release.tag.clone(),
            channel: release.channel,
            fell_back: release.fell_back,
        });
        on_event(&Event::StepFinished(Step::Resolve));
        let id = KitId {
            git_commit: release.git_commit.clone(),
            platform: cfg.platform.clone(),
        };

        let existing = self.store.find(&id)?;
        let mut staging = None;
        if existing.is_some() {
            on_event(&Event::KitReused {
                tag: release.tag.clone(),
            });
        } else {
            begin(Step::Download, step, cancel, on_event)?;
            let dir = self.store.downloads_dir(&release)?;
            for asset in self.verifier.needed_assets(&release, &id)? {
                if !is_plain_file_name(&asset.name) {
                    return Err(FlowError::new(
                        ErrorKind::Verify,
                        format!(
                            "The release lists an asset with an unsafe name: {:?}.",
                            asset.name
                        ),
                    ));
                }
                let name = asset.name.clone();
                self.downloader.download(
                    &asset,
                    &dir.join(&asset.name),
                    &mut |done, total| {
                        on_event(&Event::Downloading {
                            asset: name.clone(),
                            done,
                            total,
                        })
                    },
                    cancel,
                )?;
            }
            on_event(&Event::StepFinished(Step::Download));

            begin(Step::Verify, step, cancel, on_event)?;
            let made = self.store.new_staging(&id)?;
            match self
                .verifier
                .verify_and_extract(&release, &id, &dir, &made, cancel)
            {
                Ok(()) => staging = Some(made),
                Err(e) => {
                    self.store.discard_staging(made);
                    return Err(e);
                }
            }
            on_event(&Event::StepFinished(Step::Verify));
        }

        if let Err(e) = begin(Step::Activate, step, cancel, on_event) {
            if let Some(s) = staging.take() {
                self.store.discard_staging(s);
            }
            return Err(e);
        }
        let kit = match (staging.take(), existing) {
            (Some(s), _) => self.store.activate(s, &id)?,
            (None, Some(_)) => self.store.activate_existing(&id)?,
            (None, None) => {
                return Err(FlowError::new(
                    ErrorKind::Store,
                    "internal: no kit to activate",
                ))
            }
        };
        *activated = true;
        on_event(&Event::StepFinished(Step::Activate));

        begin(Step::CheckGame, step, cancel, on_event)?;
        let verdict = self.runner.check_game(&kit, &cfg.game, cancel)?;
        match verdict.outcome {
            Outcome::Success => on_event(&Event::GameChecked {
                ok: true,
                message: verdict.message,
            }),
            Outcome::Problem => {
                on_event(&Event::GameChecked {
                    ok: false,
                    message: verdict.message.clone(),
                });
                return Err(FlowError::new(ErrorKind::Game, verdict.message));
            }
            Outcome::Interrupted | Outcome::Forced if cancel.is_cancelled() => {
                return Err(FlowError::cancelled())
            }
            _ => return Err(FlowError::new(ErrorKind::Build, verdict.message)),
        }
        on_event(&Event::StepFinished(Step::CheckGame));

        begin(Step::Build, step, cancel, on_event)?;
        let paths = BuildPaths {
            game: cfg.game.clone(),
            work: cfg.work.clone(),
            out: cfg.out.clone(),
        };
        let result = self.runner.build(
            &kit,
            &paths,
            &mut |p| on_event(&Event::Build(p.clone())),
            cancel,
        )?;
        match result.outcome {
            Outcome::Success => {}
            Outcome::Interrupted | Outcome::Forced if cancel.is_cancelled() => {
                return Err(FlowError::cancelled())
            }
            _ => return Err(FlowError::new(ErrorKind::Build, result.message)),
        }
        on_event(&Event::StepFinished(Step::Build));

        let exe = crate::play::game_exe_path(&cfg.out);
        if !exe.is_file() {
            return Err(FlowError::new(
                ErrorKind::Game,
                format!("The build finished but {} does not exist.", exe.display()),
            ));
        }
        *step = Step::Ready;
        on_event(&Event::StepStarted(Step::Ready));
        on_event(&Event::StepFinished(Step::Ready));
        Ok(exe)
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The headless install
// ---------------------------------------------------------------------------------------------------------------

/// The arguments of `--headless-install --channel <c> [--release <tag>] --game <dir> [--data-dir <dir>]`.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct HeadlessArgs {
    pub channel: Option<Channel>,
    pub release: Option<String>,
    pub game: PathBuf,
    pub data_dir: Option<PathBuf>,
}

impl HeadlessArgs {
    pub fn request(&self) -> ReleaseRequest {
        ReleaseRequest {
            channel: self.channel,
            tag: self.release.clone(),
        }
    }
}

/// Parse the app's argument list (the whole list is fine: `--headless-install` itself is skipped; `--flag value` and
/// `--flag=value` both work). The error is a plain sentence.
pub fn parse_headless_args(args: &[String]) -> Result<HeadlessArgs, String> {
    let mut channel = None;
    let mut release = None;
    let mut game = None;
    let mut data_dir = None;
    let mut i = 0;
    while i < args.len() {
        let (flag, inline) = match args[i].split_once('=') {
            Some((f, v)) if f.starts_with("--") => (f.to_string(), Some(v.to_string())),
            _ => (args[i].clone(), None),
        };
        i += 1;
        if flag == "--headless-install" {
            continue;
        }
        if !matches!(
            flag.as_str(),
            "--channel" | "--release" | "--game" | "--data-dir"
        ) {
            return Err(format!("Unknown argument: {flag}"));
        }
        let value = match inline {
            Some(v) => v,
            None => {
                let v = args.get(i).filter(|v| !v.starts_with("--")).cloned();
                i += 1;
                v.ok_or_else(|| format!("{flag} needs a value"))?
            }
        };
        match flag.as_str() {
            "--channel" => {
                channel = Some(
                    Channel::parse(&value)
                        .ok_or_else(|| "--channel must be stable or nightly".to_string())?,
                )
            }
            "--release" => release = Some(value),
            "--game" => game = Some(PathBuf::from(value)),
            _ => data_dir = Some(PathBuf::from(value)),
        }
    }
    let game = game.ok_or_else(|| "--game <dir> is required".to_string())?;
    Ok(HeadlessArgs {
        channel,
        release,
        game,
        data_dir,
    })
}

/// Run `flow` with progress as plain lines on `out` (stdout in the app) and return the process exit code: 0 when the
/// game is installed, 1 otherwise (a failure, or a cancel through `cancel`). Never panics on a broken `out`.
pub fn headless_install(
    flow: &Flow,
    cfg: &FlowConfig,
    cancel: &CancelToken,
    out: &mut dyn std::io::Write,
) -> i32 {
    let mut last_percent: Option<(String, Option<u8>)> = None;
    let mut last_download_mark = 0u64;
    let mut last_heartbeat = 0u32;
    let mut say = |text: String| {
        let _ = writeln!(out, "[launcher] {text}");
        let _ = out.flush();
    };
    let state = flow.run(
        cfg,
        &mut |event| match event {
            Event::StepStarted(step) => say(format!("step {}", step.name())),
            Event::Resolved {
                tag,
                channel,
                fell_back,
            } => say(format!(
                "release {tag} on the {} channel{}",
                channel.name(),
                if *fell_back {
                    " (no stable release exists yet)"
                } else {
                    ""
                }
            )),
            Event::KitReused { tag } => say(format!(
                "the kit for {tag} is already installed and verified"
            )),
            Event::Downloading { asset, done, total } => {
                // at most one line per 10 percent, or per 16 MiB when the size is unknown
                let mark = match total {
                    Some(t) if *t > 0 => done * 10 / t,
                    _ => done >> 24,
                };
                if mark != last_download_mark || *done == 0 {
                    last_download_mark = mark;
                    match total {
                        Some(t) => say(format!("download {asset}: {done} of {t} bytes")),
                        None => say(format!("download {asset}: {done} bytes")),
                    }
                }
            }
            Event::GameChecked { ok, message } => say(format!(
                "game folder {}: {message}",
                if *ok { "ok" } else { "rejected" }
            )),
            Event::Build(p) => {
                if let Some(seconds) = p.heartbeat_seconds {
                    if seconds >= last_heartbeat + 60 || seconds < last_heartbeat {
                        last_heartbeat = seconds;
                        say(format!("build {} still running ({seconds} s)", p.stage));
                    }
                } else if (p.stage.clone(), p.percent) != last_percent.clone().unwrap_or_default() {
                    last_percent = Some((p.stage.clone(), p.percent));
                    let percent = p.percent.map_or("-".to_string(), |v| format!("{v}%"));
                    say(format!("build {} {percent} {}", p.stage, p.message));
                }
            }
            Event::StepFinished(_) | Event::Finished(_) => {}
        },
        cancel,
    );
    match state {
        FlowState::Ready { exe } => {
            let _ = writeln!(out, "[launcher] ready: {}", exe.display());
            0
        }
        FlowState::Failed { step, message, .. } => {
            let _ = writeln!(out, "[launcher] failed at {}: {message}", step.name());
            1
        }
        FlowState::Cancelled { step } => {
            let _ = writeln!(out, "[launcher] cancelled at {}", step.name());
            1
        }
        FlowState::Idle | FlowState::Running(_) => 1,
    }
}
