//! Owner: LU (launcher self-update). The signatures below are frozen (INTERFACES.md "Release layout 2" and
//! "Self-update"); bodies are `todo!()` until LU fills them.

use std::ffi::OsString;
use std::path::{Path, PathBuf};

use crate::feed::GitHubFeed;
use crate::flow::{Asset, CancelToken, FlowError, ReleaseRequest};

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum UpdateCheck {
    UpToDate,
    /// The channel's release is not a descendant of the running commit (behind, diverged, unknown, malformed).
    NotNewer { reason: String },
    Offer(UpdateOffer),
    /// A rate limit or a network error: silent in the UI, shown by `--check-update`.
    Unavailable { reason: String },
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct UpdateOffer {
    pub tag: String,
    pub commit: String,
    pub asset: Asset,
    pub sums: Asset,
    /// The launcher's SHA-256 from `SHA256SUMS`, read before the download and kept in memory.
    pub expected_sha256: String,
    pub page_url: String,
}

/// The validated destination of a replacement (private fields: path, parent, file identity, own commit).
#[derive(Clone, Debug)]
pub struct Target {
    _private: (),
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Placement {
    Replaced { path: PathBuf },
    LinkOnly { page_url: String, reason: String },
    /// The target changed under the lock: another launcher replaced it; the offer is abandoned.
    Stale { reason: String },
    /// The rename happened but the directory could not be made durable.
    ReplacedButNotDurable { path: PathBuf, detail: String },
}

/// `Err(reason)`: link only.
pub fn target_for_running_launcher() -> Result<Target, String> {
    todo!("LU")
}

pub fn check(
    _feed: &GitHubFeed,
    _request: &ReleaseRequest,
    _own_commit: &str,
    _cancel: &CancelToken,
) -> UpdateCheck {
    todo!("LU")
}

/// `Err(reason)`: link only, checked before anything is downloaded.
pub fn preflight(_target: &Target) -> Result<(), String> {
    todo!("LU")
}

pub fn download_and_verify(
    _offer: &UpdateOffer,
    _dir: &Path,
    _cancel: &CancelToken,
) -> Result<PathBuf, FlowError> {
    todo!("LU")
}

pub fn place(
    _verified: &Path,
    _offer: &UpdateOffer,
    _target: &Target,
) -> Result<Placement, FlowError> {
    todo!("LU")
}

pub fn restart(_path: &Path, _args: &[OsString], _old_commit: &str) -> Result<(), FlowError> {
    todo!("LU")
}

/// Journal-driven recovery at every start, before the UI, under `update.lock`.
pub fn recover_at_start(_data_dir: &Path) {
    todo!("LU")
}
