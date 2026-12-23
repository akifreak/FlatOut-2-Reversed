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
        FlowError { kind, message: message.into() }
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
    pub assets: Vec<Asset>,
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
    fn resolve(&self, request: &ReleaseRequest, cancel: &CancelToken) -> Result<Release, FlowError>;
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
    fn check_game(&self, kit: &KitHandle, game: &Path, cancel: &CancelToken) -> Result<RunResult, FlowError>;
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
    Resolved { tag: String, channel: Channel, fell_back: bool },
    /// The kit already existed and verified: download, verify and extract are skipped.
    KitReused { tag: String },
    /// Download progress of one asset.
    Downloading { asset: String, done: u64, total: Option<u64> },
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
    Ready { exe: PathBuf },
    Failed { step: Step, kind: ErrorKind, message: String },
    Cancelled { step: Step },
}
