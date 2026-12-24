//! Opt-in launcher discovery, verification, replacement and recovery.

use std::ffi::OsString;
use std::fs::{self, File, OpenOptions};
use std::io::{self, Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::Mutex;
use std::time::{Duration, Instant};

use crate::download::{read_limited, KitDownloader, MAX_LAUNCHER_BYTES, MAX_SUMS_BYTES};
use crate::feed::{
    commit_sha, is_release_tag, GitHubFeed, LAUNCHER_LINUX, LAUNCHER_WINDOWS, REPOSITORY,
};
use crate::flow::{
    Asset, CancelToken, Downloader, ErrorKind, FeedSource, FlowError, ReleaseRequest,
};
use crate::kits::{require_kind, try_lock};
use crate::paths::Dirs;
use crate::sig::TrustedKey;
use crate::verify::{launcher_magic, parse_sums};
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};

const LAUNCHER_ASSET: &str = if cfg!(windows) {
    LAUNCHER_WINDOWS
} else {
    LAUNCHER_LINUX
};

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum UpdateCheck {
    UpToDate,
    /// The newest release is not a descendant of the running commit (behind, diverged, unknown, malformed).
    NotNewer {
        reason: String,
    },
    Offer(UpdateOffer),
    /// A rate limit or a network error: silent in the UI, shown by `--check-update`.
    Unavailable {
        reason: String,
    },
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
    path: PathBuf,
    parent: PathBuf,
    identity: Identity,
    parent_identity: Identity,
    own_commit: String,
}

impl Target {
    /// Bind the target's version probe to the commit embedded in the running app.
    pub fn matches_commit(&self, running_commit: &str) -> bool {
        self.own_commit == running_commit
    }
}

#[derive(Clone, Copy, Debug, Eq, PartialEq, Deserialize, Serialize)]
struct Identity {
    volume: u64,
    file: u64,
}

#[derive(Debug, Deserialize, Serialize)]
struct Journal {
    path: PathBuf,
    parent: Identity,
    temporary: PathBuf,
    backup: Option<PathBuf>,
    old: Recorded,
    new: Recorded,
    step: JournalStep,
}

#[derive(Debug, Deserialize, Serialize)]
struct Recorded {
    identity: Identity,
    sha256: String,
}

#[derive(Debug, Deserialize, Serialize)]
enum JournalStep {
    Prepared,
    BackedUp,
    Replaced,
}

const JOURNAL: &str = "update-journal.json";
const JOURNAL_LIMIT: u64 = 64 * 1024;
static RECOVERY_NOTICE: Mutex<Option<String>> = Mutex::new(None);

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Placement {
    Replaced {
        path: PathBuf,
    },
    LinkOnly {
        page_url: String,
        reason: String,
    },
    /// The target changed under the lock: another launcher replaced it; the offer is abandoned.
    Stale {
        reason: String,
    },
    /// The rename happened but the directory could not be made durable.
    ReplacedButNotDurable {
        path: PathBuf,
        detail: String,
    },
}

/// `Err(reason)`: link only.
pub fn target_for_running_launcher() -> Result<Target, String> {
    let exe = std::env::current_exe().map_err(|error| error.to_string())?;
    #[cfg(target_os = "linux")]
    let path = appimage_path(
        &exe,
        std::env::var_os("APPIMAGE").map(PathBuf::from).as_deref(),
        std::env::var_os("APPDIR").map(PathBuf::from).as_deref(),
    )?;
    #[cfg(windows)]
    let path = exe.clone();
    let mut target = inspect_target(&path, String::new())?;
    preflight(&target)?;
    // On Linux the inner executable is the one actually mapped by this process.
    #[cfg(target_os = "linux")]
    let exe = PathBuf::from("/proc/self/exe");
    target.own_commit =
        probe_version(&exe, false, &CancelToken::new()).map_err(|error| error.message)?;
    Ok(target)
}

fn inspect_target(path: &Path, own_commit: String) -> Result<Target, String> {
    if !path.is_absolute() {
        return Err("The launcher path is not absolute".into());
    }
    let parent = path.parent().ok_or("Launcher path has no parent")?;
    require_kind(parent, true)?;
    require_kind(path, false)?;
    let path = path.canonicalize().map_err(|error| error.to_string())?;
    let parent = path
        .parent()
        .ok_or("Launcher path has no parent")?
        .to_owned();
    let mut file = open_plain(&path)?;
    launcher_magic(&mut file).map_err(|error| error.to_string())?;
    let identity = file_identity(&file).map_err(|error| error.to_string())?;
    let parent_identity = directory_identity(&parent)?;
    Ok(Target {
        path,
        parent,
        identity,
        parent_identity,
        own_commit,
    })
}

#[cfg(target_os = "linux")]
fn appimage_path(
    exe: &Path,
    image: Option<&Path>,
    appdir: Option<&Path>,
) -> Result<PathBuf, String> {
    use std::os::unix::fs::MetadataExt;
    let image = image
        .filter(|path| path.is_absolute())
        .ok_or("The launcher was not started from an AppImage")?;
    let file = open_plain(image)?;
    if file.metadata().map_err(|error| error.to_string())?.uid() != effective_uid() {
        return Err("The AppImage is not owned by the current user".into());
    }
    let appdir = appdir
        .filter(|path| path.is_absolute())
        .ok_or("The AppImage has no runtime directory")?;
    require_kind(appdir, true)?;
    let appdir = appdir.canonicalize().map_err(|error| error.to_string())?;
    if exe != appdir.join("usr/bin/FlatOut2Recomp-Launcher") {
        return Err("APPDIR is not the runtime directory of the running launcher".into());
    }

    let identity = file_identity(&file).map_err(|error| error.to_string())?;
    let mountinfo = fs::read("/proc/self/mountinfo").map_err(|error| error.to_string())?;
    if let Some(source) = fuse_source(&mountinfo, &appdir) {
        // Some FUSE variants do not expose an absolute source. In that case the
        // runtime's open mount directory and the actual running image must agree.
        let matches = if source.is_absolute() {
            entry_identity(&source).is_ok_and(|found| found == identity)
        } else {
            fs::read_link("/proc/self/fd/1023").is_ok_and(|mount| mount == appdir)
                && image.file_name() == source.file_name()
        };
        if matches {
            return Ok(image.to_owned());
        }
    } else if appdir
        .file_name()
        .and_then(|name| name.to_str())
        .is_some_and(|name| {
            name.strip_prefix("appimage_extracted_")
                .is_some_and(|hash| hash.len() == 32 && crate::feed::lowercase_hex(hash))
        })
    {
        // In extract-and-run mode the AppImage runtime waits for the AppRun child.
        // Its /proc executable identifies the source inode independent of APPIMAGE.
        let status = fs::read_to_string("/proc/self/status").map_err(|error| error.to_string())?;
        if let Some(parent) = status
            .lines()
            .find_map(|line| line.strip_prefix("PPid:"))
            .and_then(|pid| pid.trim().parse::<u32>().ok())
        {
            if File::open(format!("/proc/{parent}/exe"))
                .and_then(|exe| file_identity(&exe))
                .is_ok_and(|parent| parent == identity)
            {
                return Ok(image.to_owned());
            }
        }
    }
    Err("APPIMAGE does not identify the file this launcher was started from".into())
}

#[cfg(target_os = "linux")]
fn fuse_source(mountinfo: &[u8], appdir: &Path) -> Option<PathBuf> {
    use std::os::unix::ffi::{OsStrExt, OsStringExt};
    // mountinfo escapes whitespace and backslashes as three octal digits.
    let unescape = |mut field: &[u8]| -> OsString {
        let mut bytes = Vec::new();
        while let Some((&byte, rest)) = field.split_first() {
            if byte == b'\\'
                && rest.len() >= 3
                && rest[..3].iter().all(|b| (b'0'..=b'7').contains(b))
            {
                bytes.push(((rest[0] - b'0') << 6) | ((rest[1] - b'0') << 3) | (rest[2] - b'0'));
                field = &rest[3..];
            } else {
                bytes.push(byte);
                field = rest;
            }
        }
        OsString::from_vec(bytes)
    };
    mountinfo
        .split(|&byte| byte == b'\n')
        .filter_map(|line| {
            let mut fields = line.split(|&byte| byte == b' ');
            let mount = fields.nth(4)?;
            if unescape(mount).as_bytes() != appdir.as_os_str().as_bytes() {
                return None;
            }
            fields.find(|field| *field == b"-")?;
            let kind = fields.next()?;
            let source = fields.next()?;
            (kind == b"fuse" || kind.starts_with(b"fuse.")).then(|| PathBuf::from(unescape(source)))
        })
        .next_back()
}

#[cfg(target_os = "linux")]
fn effective_uid() -> u32 {
    unsafe extern "C" {
        fn geteuid() -> u32;
    }
    // No arguments, simply reads the process's effective ID.
    unsafe { geteuid() }
}

pub fn check(
    feed: &GitHubFeed,
    request: &ReleaseRequest,
    own_commit: &str,
    cancel: &CancelToken,
) -> UpdateCheck {
    check_with(
        feed,
        &KitDownloader::default(),
        &TrustedKey::production(),
        request,
        own_commit,
        cancel,
    )
}

fn check_with(
    feed: &GitHubFeed,
    downloader: &KitDownloader,
    key: &TrustedKey,
    request: &ReleaseRequest,
    own_commit: &str,
    cancel: &CancelToken,
) -> UpdateCheck {
    let unavailable = |reason| UpdateCheck::Unavailable { reason };
    let not_newer = |reason: &str| UpdateCheck::NotNewer {
        reason: reason.into(),
    };
    if !commit_sha(own_commit) {
        return not_newer("running commit is unknown");
    }
    let release = match feed.resolve(request, cancel) {
        Ok(release) => release,
        Err(error) => return unavailable(error.message),
    };
    if release.git_commit == own_commit {
        return UpdateCheck::UpToDate;
    }
    match feed.compare(own_commit, &release.git_commit, cancel) {
        Ok(Some(status)) if status == "ahead" => {}
        Ok(Some(status)) if status == "behind" => return not_newer("release is older"),
        Ok(Some(status)) if status == "diverged" => return not_newer("release history diverged"),
        Ok(Some(status)) if status == "identical" => return not_newer("same commit"),
        Ok(_) => return not_newer("release ancestry could not be established"),
        Err(reason) => return unavailable(reason),
    }
    let Some(asset) = release
        .launcher_assets
        .iter()
        .find(|asset| asset.name == LAUNCHER_ASSET)
    else {
        return unavailable("release has no launcher for this platform".into());
    };
    let Some(sums) = release
        .assets
        .iter()
        .find(|asset| asset.name == "SHA256SUMS")
    else {
        return unavailable("release has no SHA256SUMS".into());
    };
    let Some(minisig) = release
        .assets
        .iter()
        .find(|asset| asset.name == "SHA256SUMS.minisig")
    else {
        return unavailable("release has no SHA256SUMS.minisig".into());
    };
    let expected_sha256 =
        match launcher_checksum(downloader, key, sums, minisig, &asset.name, cancel) {
            Ok(sha) => sha,
            Err(reason) => return unavailable(reason),
        };
    UpdateCheck::Offer(UpdateOffer {
        page_url: release_page(&release.tag).expect("feed resolved a valid player tag"),
        tag: release.tag,
        commit: release.git_commit,
        asset: asset.clone(),
        sums: sums.clone(),
        expected_sha256,
    })
}

fn release_page(tag: &str) -> Option<String> {
    is_release_tag(tag).then(|| format!("https://github.com/{REPOSITORY}/releases/tag/{tag}"))
}

/// The launcher's SHA-256 from `SHA256SUMS`, read only after `SHA256SUMS.minisig` verified against `key`.
fn launcher_checksum(
    downloader: &KitDownloader,
    key: &TrustedKey,
    sums: &Asset,
    minisig: &Asset,
    name: &str,
    cancel: &CancelToken,
) -> Result<String, String> {
    let dir = tempfile::tempdir().map_err(|error| error.to_string())?;
    let fetch = |asset: &Asset| -> Result<Vec<u8>, String> {
        let path = dir.path().join(&asset.name);
        downloader
            .download(asset, &path, &mut |_, _| {}, cancel)
            .map_err(|error| error.message)?;
        read_limited(
            File::open(path).map_err(|error| error.to_string())?,
            MAX_SUMS_BYTES,
        )
        .map_err(|error| error.to_string())
    };
    let bytes = fetch(sums)?;
    let signature = fetch(minisig)?;
    key.verify_sums(&bytes, &signature)?;
    parse_sums(&bytes)?
        .get(name)
        .map(|sha| (*sha).into())
        .ok_or_else(|| format!("SHA256SUMS is missing {name}"))
}

/// `Err(reason)`: link only, checked before anything is downloaded.
pub fn preflight(target: &Target) -> Result<(), String> {
    if directory_identity(&target.parent)? != target.parent_identity
        || entry_identity(&target.path)? != target.identity
    {
        return Err("The launcher or its folder has changed".into());
    }
    writable(target)
}

#[cfg(target_os = "linux")]
fn writable(target: &Target) -> Result<(), String> {
    use std::os::unix::{ffi::OsStrExt, fs::MetadataExt};
    let uid = effective_uid();
    let parent = target
        .parent
        .symlink_metadata()
        .map_err(|error| error.to_string())?;
    let file = target
        .path
        .symlink_metadata()
        .map_err(|error| error.to_string())?;
    if file.uid() != uid || (parent.uid() != uid && parent.mode() & 0o002 != 0) {
        return Err("The AppImage or its folder is not owned or protected".into());
    }
    unsafe extern "C" {
        fn faccessat(dir: i32, path: *const std::ffi::c_char, mode: i32, flags: i32) -> i32;
    }
    let path =
        std::ffi::CString::new(target.parent.as_os_str().as_bytes()).map_err(|e| e.to_string())?;
    // AT_FDCWD, W_OK|X_OK, AT_EACCESS. This checks permissions without writing a probe.
    if parent.mode() & 0o222 == 0 || unsafe { faccessat(-100, path.as_ptr(), 3, 0x200) } != 0 {
        return Err("The AppImage folder is not writable".into());
    }
    Ok(())
}

#[cfg(windows)]
fn writable(target: &Target) -> Result<(), String> {
    use std::os::windows::fs::OpenOptionsExt;
    // Opening the directory with FILE_ADD_FILE needs FILE_FLAG_BACKUP_SEMANTICS, and an administrator's backup
    // privilege then ignores a deny entry (seen on a hosted runner). So create a real, self-deleting file instead:
    // FILE_FLAG_DELETE_ON_CLOSE.
    let nanos = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_or(0, |d| d.as_nanos());
    let probe = target
        .parent
        .join(format!(".fo2-write-probe-{}-{nanos}", std::process::id()));
    OpenOptions::new()
        .write(true)
        .create_new(true)
        .custom_flags(0x0400_0000)
        .open(&probe)
        .map_err(|error| format!("The launcher folder is not writable: {error}"))?;
    if target
        .path
        .metadata()
        .map_err(|error| error.to_string())?
        .permissions()
        .readonly()
    {
        return Err("The launcher file is read-only".into());
    }
    Ok(())
}

pub fn download_and_verify(
    offer: &UpdateOffer,
    dir: &Path,
    cancel: &CancelToken,
) -> Result<PathBuf, FlowError> {
    download_with(&KitDownloader::default(), offer, dir, cancel)
}

fn download_with(
    downloader: &KitDownloader,
    offer: &UpdateOffer,
    dir: &Path,
    cancel: &CancelToken,
) -> Result<PathBuf, FlowError> {
    if release_page(&offer.tag).is_none()
        || !commit_sha(&offer.commit)
        || offer.asset.name != LAUNCHER_ASSET
    {
        return Err(verify_error("Invalid launcher update offer"));
    }
    let dir = dir.join("launcher").join(&offer.tag);
    fs::create_dir_all(&dir).map_err(store_error)?;
    let path = dir.join(LAUNCHER_ASSET);
    downloader.download(&offer.asset, &path, &mut |_, _| {}, cancel)?;

    // Run a private copy so another launcher using the same download cache cannot change
    // the file between the hash check and process creation. Placement rechecks its own copy.
    let sandbox = tempfile::tempdir().map_err(store_error)?;
    let candidate = sandbox.path().join(LAUNCHER_ASSET);
    let source = open_plain(&path).map_err(verify_error)?;
    let mut copy = File::create_new(&candidate).map_err(store_error)?;
    io::copy(&mut source.take(MAX_LAUNCHER_BYTES + 1), &mut copy).map_err(store_error)?;
    drop(copy);
    verify_file(&candidate, &offer.expected_sha256, cancel)?;
    #[cfg(target_os = "linux")]
    {
        use std::os::unix::fs::PermissionsExt;
        fs::set_permissions(&candidate, fs::Permissions::from_mode(0o700)).map_err(store_error)?;
    }
    verify_version(&candidate, &offer.commit, cancel)?;
    Ok(path)
}

fn open_plain(path: &Path) -> Result<File, String> {
    require_kind(path, false)?;
    let mut options = OpenOptions::new();
    options.read(true);
    #[cfg(target_os = "linux")]
    {
        use std::os::unix::fs::OpenOptionsExt;
        options.custom_flags(0x20_000 | 0x800); // O_NOFOLLOW | O_NONBLOCK.
    }
    #[cfg(windows)]
    {
        use std::os::windows::fs::{MetadataExt, OpenOptionsExt};
        options.custom_flags(0x0020_0000); // FILE_FLAG_OPEN_REPARSE_POINT.
        let file = options.open(path).map_err(|error| error.to_string())?;
        let metadata = file.metadata().map_err(|error| error.to_string())?;
        if metadata.file_attributes() & 0x400 != 0 || !metadata.is_file() {
            return Err(format!("{} is not a plain file", path.display()));
        }
        return Ok(file);
    }
    #[cfg(not(windows))]
    {
        let file = options.open(path).map_err(|error| error.to_string())?;
        if !file
            .metadata()
            .map_err(|error| error.to_string())?
            .is_file()
        {
            return Err(format!("{} is not a plain file", path.display()));
        }
        Ok(file)
    }
}

fn hash(file: &mut File, cancel: &CancelToken) -> Result<String, FlowError> {
    let mut digest = Sha256::new();
    let mut buffer = [0; 64 * 1024];
    let mut remaining = MAX_LAUNCHER_BYTES;
    loop {
        if cancel.is_cancelled() {
            return Err(FlowError::cancelled());
        }
        let count = file.read(&mut buffer).map_err(verify_error)?;
        if count == 0 {
            return Ok(format!("{:x}", digest.finalize()));
        }
        remaining = remaining
            .checked_sub(count as u64)
            .ok_or_else(|| verify_error("Launcher exceeds size limit"))?;
        digest.update(&buffer[..count]);
    }
}

fn verify_file(path: &Path, expected: &str, cancel: &CancelToken) -> Result<(), FlowError> {
    let mut file = open_plain(path).map_err(verify_error)?;
    if hash(&mut file, cancel)? != expected {
        return Err(verify_error("Launcher SHA-256 does not match SHA256SUMS"));
    }
    launcher_magic(&mut file).map_err(verify_error)
}

fn verify_error(error: impl std::fmt::Display) -> FlowError {
    FlowError::new(ErrorKind::Verify, error.to_string())
}

fn store_error(error: impl std::fmt::Display) -> FlowError {
    FlowError::new(ErrorKind::Store, error.to_string())
}

fn launcher_command(path: &Path) -> Command {
    let mut command = Command::new(path);
    command
        .env_remove("APPIMAGE")
        .env_remove("APPDIR")
        .env_remove("ARGV0")
        .env_remove("OWD")
        .env_remove("TARGET_APPIMAGE");
    command
}

fn probe_version(path: &Path, extract: bool, cancel: &CancelToken) -> Result<String, FlowError> {
    let mut command = launcher_command(path);
    if cfg!(target_os = "linux") && extract {
        command.arg("--appimage-extract-and-run");
        // The runtime derives its extraction directory from the archive bytes.
        // Keep it private instead of reusing a predictable directory under /tmp.
        if let Some(parent) = path.parent() {
            command.env("TMPDIR", parent);
        }
    }
    // A file avoids deadlocking on a full stdout pipe while checking the timeout.
    let output = tempfile::tempfile().map_err(store_error)?;
    let stdout = output.try_clone().map_err(store_error)?;
    let mut child = command
        .arg("--version")
        .stdin(Stdio::null())
        .stderr(Stdio::null())
        .stdout(stdout)
        .spawn()
        .map_err(verify_error)?;
    let deadline = Instant::now() + Duration::from_secs(60);
    loop {
        match child.try_wait() {
            Ok(Some(status)) if status.success() => break,
            Ok(Some(status)) => {
                return Err(verify_error(format!(
                    "Launcher --version exited with {status}"
                )))
            }
            Ok(None) if !cancel.is_cancelled() && Instant::now() < deadline => {
                std::thread::sleep(Duration::from_millis(25));
                continue;
            }
            result => {
                let _ = child.kill();
                let _ = child.wait();
                return match result {
                    Err(error) => Err(verify_error(error)),
                    _ if cancel.is_cancelled() => Err(FlowError::cancelled()),
                    _ => Err(verify_error("Launcher --version timed out")),
                };
            }
        }
    }
    use std::io::Seek;
    let mut output = output;
    output.rewind().map_err(verify_error)?;
    let bytes = read_limited(output, 1024).map_err(verify_error)?;
    version_commit(&bytes)
}

fn version_commit(bytes: &[u8]) -> Result<String, FlowError> {
    let text = std::str::from_utf8(bytes).map_err(verify_error)?;
    let line = text
        .strip_suffix("\r\n")
        .or_else(|| text.strip_suffix('\n'))
        .unwrap_or(text);
    let commit = line
        .strip_prefix("FlatOut2Recomp-Launcher ")
        .and_then(|line| line.split_once(" ("))
        .filter(|(version, _)| !version.is_empty() && !version.chars().any(char::is_whitespace))
        .and_then(|(_, commit)| commit.strip_suffix(')'))
        .filter(|commit| commit_sha(commit))
        .ok_or_else(|| verify_error("Invalid launcher --version output"))?;
    Ok(commit.to_owned())
}

fn verify_version(path: &Path, expected: &str, cancel: &CancelToken) -> Result<(), FlowError> {
    let commit = probe_version(path, true, cancel)?;
    if commit != expected {
        return Err(verify_error(format!(
            "Launcher --version reports {commit}, expected {expected}"
        )));
    }
    Ok(())
}

pub fn place(
    verified: &Path,
    offer: &UpdateOffer,
    target: &Target,
) -> Result<Placement, FlowError> {
    let data = Dirs::system().data;
    place_in(verified, offer, target, Path::new(&data))
}

fn place_in(
    verified: &Path,
    offer: &UpdateOffer,
    target: &Target,
    data: &Path,
) -> Result<Placement, FlowError> {
    let page_url =
        release_page(&offer.tag).ok_or_else(|| verify_error("Invalid update release tag"))?;
    let link = |reason| Placement::LinkOnly {
        page_url: page_url.clone(),
        reason,
    };
    if !commit_sha(&target.own_commit) || target.own_commit == offer.commit {
        return Ok(Placement::Stale {
            reason: "The running launcher is no longer eligible for this update".into(),
        });
    }
    let _lock = match update_lock(data) {
        Ok(lock) => lock,
        Err(reason) => return Ok(link(reason)),
    };
    if !target_unchanged(target) {
        return Ok(Placement::Stale {
            reason: "The launcher was replaced by another process".into(),
        });
    }
    let journal_path = data.join(JOURNAL);
    if entry_exists(&journal_path).map_err(store_error)? {
        return Ok(link(
            "An earlier launcher replacement still needs recovery".into(),
        ));
    }
    if let Err(reason) = writable(target) {
        return Ok(link(reason));
    }
    let mut old = open_plain(&target.path).map_err(store_error)?;
    if file_identity(&old).map_err(store_error)? != target.identity {
        return Ok(Placement::Stale {
            reason: "The launcher was replaced by another process".into(),
        });
    }
    let cancel = CancelToken::new();
    let old_sha = hash(&mut old, &cancel)?;

    let candidate = open_plain(verified).map_err(verify_error)?;
    let (temporary, backup) = match make_temporary(target) {
        Ok(paths) => paths,
        Err(reason) => return Ok(link(reason)),
    };
    let mut output = temporary.reopen().map_err(store_error)?;
    if let Err(error) = io::copy(&mut candidate.take(MAX_LAUNCHER_BYTES + 1), &mut output)
        .and_then(|_| output.sync_all())
    {
        return Ok(link(format!("Could not stage the launcher: {error}")));
    }
    let new_identity = file_identity(&output).map_err(store_error)?;
    drop(output);
    verify_file(temporary.path(), &offer.expected_sha256, &cancel)?;
    #[cfg(target_os = "linux")]
    {
        use std::os::unix::fs::PermissionsExt;
        let mode = old.metadata().map_err(store_error)?.permissions().mode() & 0o755;
        if let Err(error) = temporary
            .as_file()
            .set_permissions(fs::Permissions::from_mode(mode))
            .and_then(|_| temporary.as_file().sync_all())
        {
            return Ok(link(format!("Could not set launcher permissions: {error}")));
        }
    }

    // Recheck both the parent and the file immediately before the first rename.
    if !target_unchanged(target) {
        return Ok(Placement::Stale {
            reason: "The launcher was replaced by another process".into(),
        });
    }
    if let Err(error) = sync_dir(&target.parent) {
        return Ok(link(format!("Could not sync the launcher folder: {error}")));
    }
    let mut journal = Journal {
        path: target.path.clone(),
        parent: target.parent_identity,
        temporary: temporary.path().to_owned(),
        backup,
        old: Recorded {
            identity: target.identity,
            sha256: old_sha,
        },
        new: Recorded {
            identity: new_identity,
            sha256: offer.expected_sha256.clone(),
        },
        step: JournalStep::Prepared,
    };
    if let Err(error) = write_journal(data, &journal) {
        return Ok(link(format!(
            "Could not write launcher update journal: {error}"
        )));
    }
    // From here on only the journal drives cleanup, including after process death.
    temporary.keep().map_err(store_error)?;
    drop(old);
    let swap = replace(&mut journal, data);
    match swap {
        Ok(()) => {}
        Err(SwapError::RolledBack(reason)) => {
            cleanup_prepared(data, &journal).map_err(store_error)?;
            return Ok(link(reason));
        }
        #[cfg(windows)]
        Err(SwapError::BackupKept(reason)) => return Err(store_error(reason)),
    }

    journal.step = JournalStep::Replaced;
    let result = sync_dir(&target.parent).and_then(|_| {
        if journal.backup.is_some() {
            write_journal(data, &journal)
        } else {
            remove_journal(data)
        }
    });
    let path = target.path.clone();
    Ok(match result {
        Ok(()) => Placement::Replaced { path },
        Err(error) => Placement::ReplacedButNotDurable {
            path,
            detail: error.to_string(),
        },
    })
}

fn target_unchanged(target: &Target) -> bool {
    directory_identity(&target.parent).is_ok_and(|current| current == target.parent_identity)
        && entry_identity(&target.path).is_ok_and(|current| current == target.identity)
}

fn update_lock(data: &Path) -> Result<File, String> {
    fs::create_dir_all(data).map_err(|error| error.to_string())?;
    require_kind(data, true)?;
    try_lock(&data.join("update.lock"))
}

fn entry_exists(path: &Path) -> io::Result<bool> {
    match path.symlink_metadata() {
        Ok(_) => Ok(true),
        Err(error) if error.kind() == io::ErrorKind::NotFound => Ok(false),
        Err(error) => Err(error),
    }
}

fn entry_identity(path: &Path) -> Result<Identity, String> {
    file_identity(&open_plain(path)?).map_err(|error| error.to_string())
}

fn file_identity(file: &File) -> io::Result<Identity> {
    #[cfg(target_os = "linux")]
    {
        use std::os::unix::fs::MetadataExt;
        let metadata = file.metadata()?;
        Ok(Identity {
            volume: metadata.dev(),
            file: metadata.ino(),
        })
    }
    #[cfg(windows)]
    {
        use std::os::windows::io::{AsRawHandle, RawHandle};
        #[link(name = "kernel32")]
        unsafe extern "system" {
            fn GetFileInformationByHandle(handle: RawHandle, information: *mut [u32; 13]) -> i32;
        }
        // BY_HANDLE_FILE_INFORMATION comprises 13 consecutive DWORDs.
        let mut information = [0; 13];
        if unsafe { GetFileInformationByHandle(file.as_raw_handle(), &mut information) } == 0 {
            return Err(io::Error::last_os_error());
        }
        Ok(Identity {
            volume: u64::from(information[7]),
            file: (u64::from(information[11]) << 32) | u64::from(information[12]),
        })
    }
}

fn directory_identity(path: &Path) -> Result<Identity, String> {
    require_kind(path, true)?;
    let mut options = OpenOptions::new();
    options.read(true);
    #[cfg(target_os = "linux")]
    {
        use std::os::unix::fs::OpenOptionsExt;
        options.custom_flags(0x20_000 | 0x10_000); // O_NOFOLLOW | O_DIRECTORY.
    }
    #[cfg(windows)]
    {
        use std::os::windows::fs::OpenOptionsExt;
        options.custom_flags(0x0220_0000); // BACKUP_SEMANTICS | OPEN_REPARSE_POINT.
    }
    let dir = options.open(path).map_err(|error| error.to_string())?;
    #[cfg(windows)]
    {
        use std::os::windows::fs::MetadataExt;
        if dir
            .metadata()
            .map_err(|error| error.to_string())?
            .file_attributes()
            & 0x400
            != 0
        {
            return Err("The launcher folder is a reparse point".into());
        }
    }
    file_identity(&dir).map_err(|error| error.to_string())
}

fn make_temporary(target: &Target) -> Result<(tempfile::NamedTempFile, Option<PathBuf>), String> {
    let name = target
        .path
        .file_name()
        .ok_or("Launcher path has no file name")?
        .to_str()
        .ok_or("Launcher file name cannot be recorded in the update journal")?;
    let mut builder = tempfile::Builder::new();
    #[cfg(target_os = "linux")]
    let prefix = format!(".{name}.update-");
    #[cfg(windows)]
    let prefix = format!("{name}.new-");
    builder.prefix(&prefix).rand_bytes(12);
    #[cfg(target_os = "linux")]
    {
        use std::os::unix::fs::PermissionsExt;
        builder.permissions(fs::Permissions::from_mode(0o700));
    }
    let temporary = builder
        .tempfile_in(&target.parent)
        .map_err(|error| error.to_string())?;
    #[cfg(target_os = "linux")]
    let backup = None;
    #[cfg(windows)]
    let backup = {
        let suffix = temporary
            .path()
            .file_name()
            .and_then(|name| name.to_str())
            .and_then(|name| name.strip_prefix(&prefix))
            .ok_or("Invalid launcher staging name")?;
        let backup = target.parent.join(format!("{name}.old-{suffix}"));
        if entry_exists(&backup).map_err(|error| error.to_string())? {
            return Err(format!(
                "Backup path {} is already in use",
                backup.display()
            ));
        }
        Some(backup)
    };
    Ok((temporary, backup))
}

fn sync_dir(dir: &Path) -> io::Result<()> {
    #[cfg(target_os = "linux")]
    {
        File::open(dir)?.sync_all()
    }
    #[cfg(windows)]
    {
        // Windows replacements use MoveFileExW with WRITE_THROUGH.
        let _ = dir;
        Ok(())
    }
}

fn write_journal(data: &Path, journal: &Journal) -> io::Result<()> {
    let mut temp = tempfile::NamedTempFile::new_in(data)?;
    serde_json::to_writer(&mut temp, journal)?;
    temp.flush()?;
    temp.as_file().sync_all()?;
    #[cfg(target_os = "linux")]
    temp.persist(data.join(JOURNAL))
        .map_err(|error| error.error)?;
    #[cfg(windows)]
    move_windows(temp.path(), &data.join(JOURNAL), true)?;
    sync_dir(data)
}

fn remove_journal(data: &Path) -> io::Result<()> {
    fs::remove_file(data.join(JOURNAL))?;
    sync_dir(data)
}

enum SwapError {
    RolledBack(String),
    #[cfg(windows)]
    BackupKept(String),
}

fn replace(journal: &mut Journal, data: &Path) -> Result<(), SwapError> {
    #[cfg(target_os = "linux")]
    {
        let _ = data;
        fs::rename(&journal.temporary, &journal.path).map_err(|error| {
            SwapError::RolledBack(format!("Could not replace the launcher: {error}"))
        })
    }
    #[cfg(windows)]
    replace_windows(journal, data, rename_windows)
}

#[cfg(windows)]
fn replace_windows(
    journal: &mut Journal,
    data: &Path,
    mut rename: impl FnMut(&Path, &Path) -> io::Result<()>,
) -> Result<(), SwapError> {
    let backup = journal
        .backup
        .clone()
        .expect("Windows update names a backup");
    rename(&journal.path, &backup).map_err(|error| {
        SwapError::RolledBack(format!("Could not move the previous launcher: {error}"))
    })?;
    journal.step = JournalStep::BackedUp;
    let after_backup =
        write_journal(data, journal).and_then(|()| rename(&journal.temporary, &journal.path));
    if let Err(error) = after_backup {
        return match rename(&backup, &journal.path) {
            Ok(()) => Err(SwapError::RolledBack(format!("Could not install the new launcher: {error}"))),
            Err(rollback) => Err(SwapError::BackupKept(format!(
                "Could not install the new launcher ({error}) or restore it ({rollback}); your previous launcher is at {}",
                backup.display()
            ))),
        };
    }
    Ok(())
}

#[cfg(windows)]
fn rename_windows(from: &Path, to: &Path) -> io::Result<()> {
    retry_windows(|| move_windows(from, to, false))
}

#[cfg(windows)]
fn retry_windows(mut operation: impl FnMut() -> io::Result<()>) -> io::Result<()> {
    for _ in 0..3 {
        match operation() {
            Ok(()) => return Ok(()),
            Err(error) if matches!(error.raw_os_error(), Some(5 | 32 | 33)) => {
                std::thread::sleep(Duration::from_millis(500));
            }
            Err(error) => return Err(error),
        }
    }
    operation()
}

#[cfg(windows)]
fn move_windows(from: &Path, to: &Path, replace: bool) -> io::Result<()> {
    use std::os::windows::ffi::OsStrExt;
    #[link(name = "kernel32")]
    unsafe extern "system" {
        fn MoveFileExW(from: *const u16, to: *const u16, flags: u32) -> i32;
    }
    let wide = |path: &Path| -> Vec<u16> { path.as_os_str().encode_wide().chain([0]).collect() };
    let from = wide(from);
    let to = wide(to);
    // MOVEFILE_WRITE_THROUGH and optionally MOVEFILE_REPLACE_EXISTING (journal only).
    if unsafe { MoveFileExW(from.as_ptr(), to.as_ptr(), 8 | u32::from(replace)) } == 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(())
}

fn recorded_at(path: &Path, record: &Recorded) -> Result<bool, String> {
    if !entry_exists(path).map_err(|error| error.to_string())? {
        return Ok(false);
    }
    let mut file = open_plain(path)?;
    let identity = file_identity(&file).map_err(|error| error.to_string())?;
    if identity != record.identity {
        return Ok(false);
    }
    hash(&mut file, &CancelToken::new())
        .map(|actual| actual == record.sha256)
        .map_err(|error| error.message)
}

fn remove_recorded(path: &Path, record: &Recorded) -> Result<(), String> {
    if recorded_at(path, record)? {
        #[cfg(windows)]
        let removal = retry_windows(|| fs::remove_file(path));
        #[cfg(target_os = "linux")]
        let removal = fs::remove_file(path);
        removal.map_err(|error| format!("Remove {}: {error}", path.display()))?;
    }
    Ok(())
}

fn cleanup_prepared(data: &Path, journal: &Journal) -> Result<(), String> {
    remove_recorded(&journal.temporary, &journal.new)?;
    sync_dir(journal.path.parent().expect("journal has a target parent"))
        .map_err(|e| e.to_string())?;
    remove_journal(data).map_err(|error| error.to_string())
}

fn valid_journal(journal: &Journal) -> Result<(), String> {
    let parent = journal
        .path
        .parent()
        .filter(|path| path.is_absolute())
        .ok_or("Invalid launcher path in update journal")?;
    let name = journal
        .path
        .file_name()
        .and_then(|name| name.to_str())
        .ok_or("Invalid launcher name in update journal")?;
    let sibling = |path: &Path, prefix: &str| {
        path.parent() == Some(parent)
            && path
                .file_name()
                .and_then(|name| name.to_str())
                .and_then(|name| name.strip_prefix(prefix))
                .is_some_and(|suffix| {
                    suffix.len() == 12 && suffix.bytes().all(|b| b.is_ascii_alphanumeric())
                })
    };
    let valid_names = if cfg!(windows) {
        sibling(&journal.temporary, &format!("{name}.new-"))
            && journal
                .backup
                .as_deref()
                .is_some_and(|path| sibling(path, &format!("{name}.old-")))
    } else {
        sibling(&journal.temporary, &format!(".{name}.update-")) && journal.backup.is_none()
    };
    if !valid_names || directory_identity(parent)? != journal.parent {
        return Err("The launcher update journal does not match the launcher folder".into());
    }
    Ok(())
}

/// Journal-driven recovery at every start, before the UI, under `update.lock`.
pub fn recover_at_start(data_dir: &Path) {
    let current_exe = std::env::current_exe()
        .ok()
        .and_then(|path| path.canonicalize().ok());
    let notice = recover(data_dir, current_exe.as_deref()).err();
    if let Ok(mut last) = RECOVERY_NOTICE.lock() {
        *last = notice;
    }
}

/// A pending recovery error for the launcher to display after startup.
pub fn take_recovery_notice() -> Option<String> {
    RECOVERY_NOTICE.lock().ok()?.take()
}

fn recover(data: &Path, running: Option<&Path>) -> Result<(), String> {
    let path = data.join(JOURNAL);
    if !entry_exists(&path).map_err(|error| error.to_string())? {
        return Ok(());
    }
    let _lock = update_lock(data)?;
    // The writer may have finished while this process was starting.
    if !entry_exists(&path).map_err(|error| error.to_string())? {
        return Ok(());
    }
    let bytes =
        read_limited(open_plain(&path)?, JOURNAL_LIMIT).map_err(|error| error.to_string())?;
    let journal: Journal = serde_json::from_slice(&bytes).map_err(|error| error.to_string())?;
    valid_journal(&journal)?;
    if recorded_at(&journal.path, &journal.new)? {
        if let Some(backup) = &journal.backup {
            if running != Some(journal.path.as_path()) {
                return Ok(());
            }
            remove_recorded(backup, &journal.old)?;
        }
        return cleanup_prepared(data, &journal);
    }
    if recorded_at(&journal.path, &journal.old)? {
        return cleanup_prepared(data, &journal);
    }

    #[cfg(windows)]
    if let Some(backup) = &journal.backup {
        if !entry_exists(&journal.path).map_err(|error| error.to_string())?
            && recorded_at(backup, &journal.old)?
        {
            // After the first rename, restore the previous launcher without
            // overwriting any file created since the interruption.
            rename_windows(backup, &journal.path).map_err(|error| {
                format!(
                    "Could not restore the launcher: {error}; your previous launcher is at {}",
                    backup.display()
                )
            })?;
            return cleanup_prepared(data, &journal);
        }
        return Err(format!(
            "Launcher update needs recovery; check the previous launcher at {}",
            backup.display()
        ));
    }
    Err(format!(
        "Launcher update needs recovery at {}",
        journal.path.display()
    ))
}

fn restart_args(args: &[OsString], old_commit: &str) -> Vec<OsString> {
    let mut original = args.iter();
    let mut clean = Vec::new();
    while let Some(arg) = original.next() {
        if arg == "--updated-from" || arg == "--data-dir" {
            original.next();
        } else if arg != "--self-update" && arg != "--check-update" && arg != "--restart" {
            clean.push(arg.clone());
        }
    }
    clean.extend([OsString::from("--updated-from"), OsString::from(old_commit)]);
    clean
}

pub fn restart(path: &Path, args: &[OsString], old_commit: &str) -> Result<(), FlowError> {
    if !commit_sha(old_commit) {
        return Err(store_error(
            "Cannot restart with an invalid previous commit",
        ));
    }
    let mut command = launcher_command(path);
    #[cfg(target_os = "linux")]
    if std::env::var_os("APPDIR")
        .as_deref()
        .map(Path::new)
        .and_then(Path::file_name)
        .and_then(|name| name.to_str())
        .is_some_and(|name| name.starts_with("appimage_extracted_"))
    {
        command.arg("--appimage-extract-and-run");
    }
    command
        .args(restart_args(args, old_commit))
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null());
    #[cfg(target_os = "linux")]
    {
        use std::os::unix::process::CommandExt;
        unsafe extern "C" {
            fn setsid() -> i32;
        }
        // Only async-signal-safe operations between fork and exec.
        unsafe {
            command.pre_exec(|| {
                if setsid() < 0 {
                    return Err(io::Error::last_os_error());
                }
                Ok(())
            });
        }
    }
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x208); // DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP.
    }
    command
        .spawn()
        .map(|_| ())
        .map_err(|error| store_error(format!("Restart launcher: {error}")))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::download::test_server::{reply, spawn};
    use crate::sig::testkit::TestKey;
    use serde_json::json;

    // v0.1.0~100, v0.1.0, and v0.1.0~101: actual repository ancestors.
    const OWN: &str = "d6ca1a58a6c45b41c057ec3f7b1f5ee1e52758d7";
    const NEW: &str = "e648f8682f5487fd6812e045d42a1bb809c554e1";
    const OLDER: &str = "feeeeef6327379ec7f60f75bb81124631656331f";
    const TAG: &str = "v0.2.0";

    fn offer(bytes: &[u8], base: &str) -> UpdateOffer {
        UpdateOffer {
            tag: TAG.into(),
            commit: NEW.into(),
            asset: Asset {
                name: LAUNCHER_ASSET.into(),
                url: format!("{base}/releases/assets/1#rev"),
                size: bytes.len() as u64,
            },
            sums: Asset {
                name: "SHA256SUMS".into(),
                url: format!("{base}/releases/assets/2#rev"),
                size: 0,
            },
            expected_sha256: format!("{:x}", Sha256::digest(bytes)),
            page_url: release_page(TAG).unwrap(),
        }
    }

    fn release(
        id: u64,
        tag: &str,
        prerelease: bool,
        names: &[&str],
        sums_size: usize,
        sig_size: usize,
    ) -> String {
        reply(
            "200 OK",
            "",
            &json!({
                "id": id, "tag_name": tag, "prerelease": prerelease, "draft": false,
                "published_at": "2026-12-24T00:00:00Z", "html_url": "https://untrusted.invalid",
                "assets": names.iter().enumerate().map(|(index, name)| json!({
                    "id": id + index as u64, "name": name,
                    "size": if *name == "SHA256SUMS" { sums_size } else if *name == "SHA256SUMS.minisig" { sig_size } else { 6 },
                    "updated_at": "2026-12-24T00:00:00Z",
                    "browser_download_url": "https://untrusted.invalid",
                })).collect::<Vec<_>>(),
            })
            .to_string(),
        )
    }

    fn check_fixture(
        tag: &str,
        commit: &str,
        response: Option<String>,
        sums: Option<&str>,
    ) -> UpdateCheck {
        let signature = sums.map(|sums| TestKey::new(1).sign(sums.as_bytes()));
        check_fixture_signed(tag, commit, response, sums, signature)
    }

    /// `signature` is the `SHA256SUMS.minisig` body the server returns (the launcher trusts `TestKey::new(1)`).
    fn check_fixture_signed(
        tag: &str,
        commit: &str,
        response: Option<String>,
        sums: Option<&str>,
        signature: Option<Vec<u8>>,
    ) -> UpdateCheck {
        let kit_tag = format!("kit-{commit}");
        let sum_bytes = sums.map_or(0, str::len);
        let sig_bytes = signature.as_ref().map_or(0, Vec::len);
        let object = reply(
            "200 OK",
            "",
            &json!({"object": {"type": "commit", "sha": commit}}).to_string(),
        );
        let mut steps = vec![
            (
                vec![format!("/releases/tags/{tag}")],
                release(100, tag, false, &[LAUNCHER_WINDOWS, LAUNCHER_LINUX], 0, 0),
            ),
            (vec![format!("/git/ref/tags/{tag}")], object.clone()),
            (
                vec![format!("/releases/tags/{kit_tag}")],
                release(
                    200,
                    &kit_tag,
                    true,
                    &[
                        "SHA256SUMS",
                        "SHA256SUMS.minisig",
                        "fo2-kit-linux-x64.tar.zst",
                        "fo2-kit-win-x64.zip",
                        "fo2-kit-linux-x64-manifest.json",
                        "fo2-kit-win-x64-manifest.json",
                        "fo2-kit-linux-x64-LICENSES.txt",
                        "fo2-kit-win-x64-LICENSES.txt",
                        "ffmpeg-linux-x64-config.txt",
                        "ffmpeg-win-x64-config.txt",
                        "ffmpeg-8.1.4.tar.xz",
                    ],
                    sum_bytes,
                    sig_bytes,
                ),
            ),
            (vec![format!("/git/ref/tags/{kit_tag}")], object),
        ];
        if let Some(response) = response {
            steps.push((vec![format!("/compare/{OWN}...{commit}")], response));
        }
        if let Some(sums) = sums {
            steps.push((
                vec!["/releases/assets/200".into()],
                reply("200 OK", "", sums),
            ));
        }
        if let Some(signature) = signature {
            steps.push((
                vec!["/releases/assets/201".into()],
                reply("200 OK", "", &String::from_utf8(signature).unwrap()),
            ));
        }
        let (base, server) = spawn(steps);
        let request = ReleaseRequest {
            tag: Some(tag.into()),
        };
        let download = KitDownloader::for_test(&base);
        let result = check_with(
            &GitHubFeed::for_test(base),
            &download,
            &TestKey::new(1).trusted(),
            &request,
            OWN,
            &CancelToken::new(),
        );
        server.join().unwrap();
        result
    }

    #[test]
    fn newer_release_offers_and_older_does_not() {
        let expected = "c".repeat(64);
        let sums = format!("{expected}  {LAUNCHER_ASSET}\n");
        let fixture = check_fixture(
            TAG,
            NEW,
            Some(reply("200 OK", "", r#"{"status":"ahead","ahead_by":219}"#)),
            Some(&sums),
        );
        let UpdateCheck::Offer(found) = fixture else {
            panic!("{fixture:?}")
        };
        assert_eq!(found.expected_sha256, expected);
        assert_eq!(found.commit, NEW);
        assert_eq!(found.page_url, release_page(TAG).unwrap());
        assert_eq!(found.asset.name, LAUNCHER_ASSET);
        assert_eq!(
            check_fixture(
                TAG,
                OLDER,
                Some(reply("200 OK", "", r#"{"status":"behind"}"#)),
                None
            ),
            UpdateCheck::NotNewer {
                reason: "release is older".into()
            }
        );
    }

    #[test]
    fn same_unknown_or_ambiguous_commits_never_offer() {
        assert_eq!(check_fixture(TAG, OWN, None, None), UpdateCheck::UpToDate);
        let request = ReleaseRequest::default();
        assert!(matches!(
            check(
                &GitHubFeed::default(),
                &request,
                "unknown",
                &CancelToken::new()
            ),
            UpdateCheck::NotNewer { .. }
        ));
        for response in [
            reply("200 OK", "", r#"{"status":"diverged"}"#),
            reply("200 OK", "", r#"{"status":"identical"}"#),
            reply("200 OK", "", r#"{"status":"surprise"}"#),
            reply("200 OK", "", "{}"),
            reply("200 OK", "", "not JSON"),
            reply("200 OK", "", &" ".repeat(1024 * 1024 + 1)),
            reply("404 Not Found", "", ""),
        ] {
            assert!(matches!(
                check_fixture(TAG, NEW, Some(response), None),
                UpdateCheck::NotNewer { .. }
            ));
        }
        assert!(
            matches!(check_fixture(TAG, NEW, Some(reply("429 Too Many Requests", "Retry-After: 30\r\n", "")), None),
            UpdateCheck::Unavailable { reason } if reason.contains("rate limit"))
        );
    }

    #[test]
    fn an_unsigned_wrongly_signed_or_tampered_sums_file_never_offers() {
        let expected = "c".repeat(64);
        let sums = format!("{expected}  {LAUNCHER_ASSET}\n");
        let ahead = || reply("200 OK", "", r#"{"status":"ahead"}"#);
        let other_sums = format!("{}  {LAUNCHER_ASSET}\n", "d".repeat(64));
        let signatures = [
            // signed by another key
            TestKey::new(2).sign(sums.as_bytes()),
            // a valid signature over different sums (the sums were tampered with)
            TestKey::new(1).sign(other_sums.as_bytes()),
            // a legacy (non-prehashed) signature
            TestKey::new(1).sign_legacy(sums.as_bytes()),
            b"not a signature\n".to_vec(),
        ];
        for signature in signatures {
            let result =
                check_fixture_signed(TAG, NEW, Some(ahead()), Some(&sums), Some(signature));
            assert!(
                matches!(&result, UpdateCheck::Unavailable { reason } if reason.contains("SHA256SUMS")),
                "{result:?}"
            );
        }
        // sanity: the same fixture with the right signature offers
        assert!(matches!(
            check_fixture(TAG, NEW, Some(ahead()), Some(&sums)),
            UpdateCheck::Offer(_)
        ));
    }

    #[test]
    fn launcher_checksum_line_is_required_before_offering() {
        let sums = format!("{}  unrelated\n", "a".repeat(64));
        assert!(
            matches!(check_fixture(TAG, NEW, Some(reply("200 OK", "", r#"{"status":"ahead"}"#)), Some(&sums)),
            UpdateCheck::Unavailable { reason } if reason.contains("missing"))
        );
    }

    #[test]
    fn download_rejects_wrong_checksum_and_matching_checksum_with_wrong_magic() {
        for valid_hash in [false, true] {
            let content = "Not an executable";
            let (base, server) = spawn(vec![(
                vec!["/releases/assets/1".into()],
                reply("200 OK", "", content),
            )]);
            let mut offer = offer(content.as_bytes(), &base);
            if !valid_hash {
                offer.expected_sha256 = "b".repeat(64);
            }
            let dir = tempfile::tempdir().unwrap();
            let error = download_with(
                &KitDownloader::for_test(&base),
                &offer,
                dir.path(),
                &CancelToken::new(),
            )
            .unwrap_err();
            assert_eq!(error.kind, ErrorKind::Verify);
            assert_eq!(error.message.contains("SHA-256"), !valid_hash);
            server.join().unwrap();
        }
    }

    #[test]
    fn version_output_requires_one_launcher_line_with_a_full_commit() {
        let version = format!("FlatOut2Recomp-Launcher 0.1.0 ({OWN})");
        assert_eq!(version_commit(version.as_bytes()).unwrap(), OWN);
        assert_eq!(
            version_commit(format!("{version}\r\n").as_bytes()).unwrap(),
            OWN
        );
        assert!(version_commit(format!("{version}\n\n").as_bytes()).is_err());
        assert!(version_commit(b"FlatOut2Recomp-Launcher 0.1.0 (unknown)").is_err());
    }

    #[cfg(target_os = "linux")]
    #[test]
    fn version_probe_checks_commit_and_cleans_appimage_environment() {
        use std::os::unix::fs::PermissionsExt;
        let dir = tempfile::tempdir().unwrap();
        let launcher = dir.path().join("probe");
        fs::write(&launcher, format!(
            "#!/bin/sh\n[ \"$1\" = --appimage-extract-and-run ] && [ \"$2\" = --version ] || exit 1\n\
             [ -z \"${{APPIMAGE+x}}${{APPDIR+x}}${{ARGV0+x}}${{OWD+x}}\" ] || exit 2\n\
             printf '%s\\n' 'FlatOut2Recomp-Launcher 0.1.0 ({OWN})'\n"
        )).unwrap();
        fs::set_permissions(&launcher, fs::Permissions::from_mode(0o700)).unwrap();
        assert!(verify_version(&launcher, NEW, &CancelToken::new())
            .unwrap_err()
            .message
            .contains(OWN));
        verify_version(&launcher, OWN, &CancelToken::new()).unwrap();
    }

    #[cfg(windows)]
    #[test]
    fn windows_version_probe_rejects_a_different_commit() {
        let dir = tempfile::tempdir().unwrap();
        let launcher = dir.path().join("probe.cmd");
        fs::write(&launcher, format!(
            "@echo off\r\nif not \"%1\" == \"--version\" exit /b 1\r\necho FlatOut2Recomp-Launcher 0.1.0 ^({OWN}^)\r\n"
        )).unwrap();
        assert!(verify_version(&launcher, NEW, &CancelToken::new())
            .unwrap_err()
            .message
            .contains(OWN));
        verify_version(&launcher, OWN, &CancelToken::new()).unwrap();
    }

    fn launcher_bytes(marker: u8) -> Vec<u8> {
        let mut bytes = vec![0; 128];
        if cfg!(windows) {
            bytes[..2].copy_from_slice(b"MZ");
            bytes[60] = 64;
            bytes[64..70].copy_from_slice(b"PE\0\0\x64\x86");
        } else {
            bytes[..4].copy_from_slice(b"\x7fELF");
            bytes[8..11].copy_from_slice(b"AI\x02");
        }
        bytes[127] = marker;
        bytes
    }

    struct Fixture {
        _root: tempfile::TempDir,
        target: Target,
        data: PathBuf,
        candidate: PathBuf,
        offer: UpdateOffer,
    }

    fn placement_fixture() -> Fixture {
        let root = tempfile::tempdir().unwrap();
        let folder = root.path().join("launcher");
        fs::create_dir(&folder).unwrap();
        let path = folder.join("My Launcher.exe");
        fs::write(&path, launcher_bytes(1)).unwrap();
        let target = inspect_target(&path, OWN.into()).unwrap();
        let data = root.path().join("data");
        let candidate = root.path().join("candidate");
        let bytes = launcher_bytes(2);
        fs::write(&candidate, &bytes).unwrap();
        Fixture {
            _root: root,
            target,
            data,
            candidate,
            offer: offer(&bytes, "unused"),
        }
    }

    #[test]
    fn one_placement_wins_and_unrelated_new_and_old_files_survive() {
        let f = placement_fixture();
        let lock = update_lock(&f.data).unwrap();
        let locked = std::thread::scope(|scope| {
            scope
                .spawn(|| place_in(&f.candidate, &f.offer, &f.target, &f.data).unwrap())
                .join()
                .unwrap()
        });
        assert!(matches!(locked, Placement::LinkOnly { .. }));
        assert_eq!(fs::read_dir(&f.target.parent).unwrap().count(), 1);
        drop(lock);

        for name in ["My Launcher.exe.old-unused", "My Launcher.exe.new-unused"] {
            fs::write(f.target.parent.join(name), name).unwrap();
        }
        assert!(matches!(
            place_in(&f.candidate, &f.offer, &f.target, &f.data).unwrap(),
            Placement::Replaced { .. }
        ));
        assert_eq!(fs::read(&f.target.path).unwrap(), launcher_bytes(2));
        assert!(matches!(
            place_in(&f.candidate, &f.offer, &f.target, &f.data).unwrap(),
            Placement::Stale { .. }
        ));
        recover(&f.data, Some(&f.target.path)).unwrap();
        for name in ["My Launcher.exe.old-unused", "My Launcher.exe.new-unused"] {
            assert_eq!(
                fs::read(f.target.parent.join(name)).unwrap(),
                name.as_bytes()
            );
        }
    }

    #[test]
    fn placement_rehashes_the_cache_before_any_rename() {
        let f = placement_fixture();
        fs::write(&f.candidate, launcher_bytes(3)).unwrap();
        assert!(place_in(&f.candidate, &f.offer, &f.target, &f.data)
            .unwrap_err()
            .message
            .contains("SHA-256"));
        assert_eq!(fs::read(&f.target.path).unwrap(), launcher_bytes(1));
        assert_eq!(fs::read_dir(&f.target.parent).unwrap().count(), 1);
    }

    #[cfg(target_os = "linux")]
    #[test]
    fn read_only_appimage_folder_fails_preflight() {
        use std::os::unix::fs::PermissionsExt;
        let f = placement_fixture();
        fs::set_permissions(&f.target.parent, fs::Permissions::from_mode(0o555)).unwrap();
        let result = preflight(&f.target);
        fs::set_permissions(&f.target.parent, fs::Permissions::from_mode(0o755)).unwrap();
        assert!(result.unwrap_err().contains("not writable"));
    }

    #[cfg(target_os = "linux")]
    #[test]
    fn appimage_target_checks_the_runtime_and_rejects_missing_or_linked_paths() {
        use std::os::unix::fs::symlink;
        let f = placement_fixture();
        let dir = f._root.path();
        let appdir = dir.join("appimage_extracted_00000000000000000000000000000000");
        fs::create_dir(&appdir).unwrap();
        let exe = appdir.join("usr/bin/FlatOut2Recomp-Launcher");
        let link = dir.join("link.AppImage");
        symlink(&f.target.path, &link).unwrap();
        assert!(appimage_path(&exe, None, Some(&appdir)).is_err());
        assert!(appimage_path(&exe, Some(&link), Some(&appdir)).is_err());
        assert!(appimage_path(&exe, Some(&f.target.path), Some(&appdir))
            .unwrap_err()
            .contains("does not identify"));
        assert_eq!(
            fuse_source(
                b"31 20 0:27 / /tmp/.mount_A\\040B ro - fuse /tmp/A\\040B.AppImage ro",
                Path::new("/tmp/.mount_A B")
            ),
            Some(PathBuf::from("/tmp/A B.AppImage"))
        );
    }

    fn prepared(f: &Fixture) -> Journal {
        let (temporary, backup) = make_temporary(&f.target).unwrap();
        fs::copy(&f.candidate, temporary.path()).unwrap();
        let journal = Journal {
            path: f.target.path.clone(),
            parent: f.target.parent_identity,
            temporary: temporary.path().to_owned(),
            backup,
            old: Recorded {
                identity: f.target.identity,
                sha256: format!("{:x}", Sha256::digest(launcher_bytes(1))),
            },
            new: Recorded {
                identity: entry_identity(temporary.path()).unwrap(),
                sha256: f.offer.expected_sha256.clone(),
            },
            step: JournalStep::Prepared,
        };
        fs::create_dir_all(&f.data).unwrap();
        write_journal(&f.data, &journal).unwrap();
        temporary.keep().unwrap();
        journal
    }

    #[test]
    fn startup_recovers_prepared_and_replaced_journals() {
        let f = placement_fixture();
        let journal = prepared(&f);
        recover(&f.data, Some(&journal.path)).unwrap();
        assert_eq!(fs::read(&journal.path).unwrap(), launcher_bytes(1));
        assert!(!journal.temporary.exists());
        assert!(!f.data.join(JOURNAL).exists());

        let mut journal = prepared(&f);
        assert!(replace(&mut journal, &f.data).is_ok());
        assert!(
            f.data.join(JOURNAL).exists(),
            "simulated crash before final journal write"
        );
        recover(&f.data, Some(&journal.path)).unwrap();
        assert_eq!(fs::read(&journal.path).unwrap(), launcher_bytes(2));
        assert!(!journal.temporary.exists());
        assert!(!f.data.join(JOURNAL).exists());
        if let Some(backup) = &journal.backup {
            assert!(!backup.exists());
        }
    }

    #[cfg(windows)]
    #[test]
    fn windows_second_rename_failure_rolls_back_or_keeps_backup() {
        for rollback_succeeds in [true, false] {
            let f = placement_fixture();
            let mut journal = prepared(&f);
            let backup = journal.backup.clone().unwrap();
            let mut attempt = 0;
            let result = replace_windows(&mut journal, &f.data, |from, to| {
                attempt += 1;
                if attempt == 1 || (attempt == 3 && rollback_succeeds) {
                    rename_windows(from, to)
                } else {
                    Err(io::Error::other("simulated sharing failure"))
                }
            });
            if rollback_succeeds {
                assert!(matches!(result, Err(SwapError::RolledBack(_))));
                assert_eq!(fs::read(&journal.path).unwrap(), launcher_bytes(1));
                assert!(!backup.exists());
            } else {
                assert!(matches!(result, Err(SwapError::BackupKept(message))
                    if message.contains(&backup.display().to_string())));
                assert!(!journal.path.exists());
                assert_eq!(fs::read(&backup).unwrap(), launcher_bytes(1));
                assert!(f.data.join(JOURNAL).exists());
            }
            recover(&f.data, Some(&journal.path)).unwrap();
            assert_eq!(fs::read(&journal.path).unwrap(), launcher_bytes(1));
            assert!(!f.data.join(JOURNAL).exists());
            assert!(!backup.exists());
        }
    }

    #[cfg(windows)]
    #[test]
    #[ignore = "child executable for the Windows rename test"]
    fn windows_rename_child() {
        let signal = std::env::var_os("FO2_UPDATE_TEST_SIGNAL").unwrap();
        fs::write(signal, "").unwrap();
        std::thread::sleep(Duration::from_secs(30));
    }

    #[cfg(windows)]
    #[test]
    fn windows_replaces_a_running_executable_and_cleans_up_on_next_start() {
        let f = placement_fixture();
        fs::copy(std::env::current_exe().unwrap(), &f.target.path).unwrap();
        let target = inspect_target(&f.target.path, OWN.into()).unwrap();
        let signal = f._root.path().join("running");
        let mut child = Command::new(&target.path)
            .args([
                "--exact",
                "update::tests::windows_rename_child",
                "--ignored",
            ])
            .env("FO2_UPDATE_TEST_SIGNAL", &signal)
            .spawn()
            .unwrap();
        let deadline = Instant::now() + Duration::from_secs(10);
        while !signal.exists() && Instant::now() < deadline {
            std::thread::sleep(Duration::from_millis(10));
        }
        let result = if signal.exists() {
            place_in(&f.candidate, &f.offer, &target, &f.data)
        } else {
            Err(store_error("child did not start"))
        };
        let _ = child.kill();
        child.wait().unwrap();
        assert!(
            matches!(result, Ok(Placement::Replaced { .. })),
            "{result:?}"
        );
        assert_eq!(fs::read(&target.path).unwrap(), launcher_bytes(2));
        recover(&f.data, None).unwrap();
        assert!(f.data.join(JOURNAL).exists());
        recover(&f.data, Some(&target.path)).unwrap();
        assert!(!f.data.join(JOURNAL).exists());
    }

    #[cfg(windows)]
    #[test]
    fn windows_directory_acl_denies_preflight() {
        let f = placement_fixture();
        let command = |action: &str, rights: &str| {
            Command::new("icacls")
                .arg(&f.target.parent)
                .args([action, rights])
                .output()
                .unwrap()
        };
        let deny = command("/deny", "*S-1-1-0:(WD)");
        let result = preflight(&f.target);
        let direct_create = File::create_new(f.target.parent.join("acl-probe"));
        let restore = command("/remove:d", "*S-1-1-0");
        if std::env::var_os("WINEPREFIX").is_some()
            && (!deny.status.success() || direct_create.is_ok())
        {
            // Some Wine filesystems do not enforce Windows directory ACLs.
            eprintln!(
                "Wine did not enforce the Windows directory ACL; native Windows must verify it"
            );
            return;
        }
        assert!(deny.status.success(), "{deny:?}");
        assert!(restore.status.success(), "{restore:?}");
        // preflight must agree with what the OS really allows: a hosted runner's administrator token can create a
        // file despite the deny entry (seen in CI on 2026-12-24), and then there is nothing to refuse.
        match direct_create {
            Err(error) => {
                assert_eq!(error.kind(), io::ErrorKind::PermissionDenied);
                assert!(result.unwrap_err().contains("not writable"));
            }
            Ok(_) => {
                eprintln!("this account can create files despite the deny entry; preflight agrees: {result:?}");
                assert!(result.is_ok(), "{result:?}");
            }
        }
    }

    #[test]
    fn restart_strips_update_flags_and_retains_the_other_arguments() {
        let original = [
            "--self-update",
            "--restart",
            "--check-update",
            "--updated-from",
            NEW,
            "--data-dir",
            "/data",
            "--game-flag",
        ];
        assert_eq!(
            restart_args(&original.map(OsString::from), OWN),
            ["--game-flag", "--updated-from", OWN].map(OsString::from)
        );
    }
}
