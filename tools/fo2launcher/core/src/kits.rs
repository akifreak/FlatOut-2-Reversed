//! Disk-backed kit store. Open one store per flow; the lock spans the whole flow.

use crate::download::{read_limited, KitDownloader};
use crate::feed::{commit_sha, tag_channel, GitHubFeed};
use crate::flow::{
    BuildRunner, CancelToken, ErrorKind, Event, Flow, FlowConfig, FlowError, FlowState, KitHandle,
    KitId, KitStore, Release, Staging, Step,
};
use crate::verify::{checked_installed, ArchiveKitVerifier, KitPlatform};
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::cell::RefCell;
use std::collections::HashMap;
use std::fs::{self, File, Metadata, OpenOptions};
use std::io::{self, Write};
use std::path::{Path, PathBuf};

const STATE_LIMIT: u64 = 4096;

fn is_link(meta: &Metadata) -> bool {
    #[cfg(windows)]
    {
        use std::os::windows::fs::MetadataExt;
        // Includes directory junctions and other reparse points, not just symbolic links.
        meta.file_attributes() & 0x400 != 0
    }
    #[cfg(not(windows))]
    meta.file_type().is_symlink()
}

pub(crate) fn require_kind(path: &Path, directory: bool) -> Result<(), String> {
    let meta = path
        .symlink_metadata()
        .map_err(|e| format!("Inspect {}: {e}", path.display()))?;
    let correct = if directory {
        meta.is_dir()
    } else {
        meta.is_file()
    };
    if is_link(&meta) || !correct {
        return Err(format!(
            "{} is not a plain {}",
            path.display(),
            if directory { "directory" } else { "file" }
        ));
    }
    Ok(())
}

pub(crate) fn try_lock(path: &Path) -> Result<File, String> {
    if exists(path)? {
        require_kind(path, false)?;
    }
    let mut options = OpenOptions::new();
    options.read(true).write(true).create(true).truncate(false);
    #[cfg(target_os = "linux")]
    {
        use std::os::unix::fs::OpenOptionsExt;
        options.custom_flags(0x20_000); // O_NOFOLLOW on Linux x86-64.
    }
    #[cfg(windows)]
    {
        use std::os::windows::fs::OpenOptionsExt;
        options.custom_flags(0x0020_0000); // FILE_FLAG_OPEN_REPARSE_POINT.
    }
    let file = options
        .open(path)
        .map_err(|e| format!("Open lock {}: {e}", path.display()))?;
    if is_link(&file.metadata().map_err(|e| e.to_string())?) {
        return Err(format!("Lock is a link: {}", path.display()));
    }
    file.try_lock().map_err(|e| {
        format!(
            "Kit store is busy or could not lock {}: {e}",
            path.display()
        )
    })?;
    Ok(file)
}

fn exists(path: &Path) -> Result<bool, String> {
    match path.symlink_metadata() {
        Ok(_) => Ok(true),
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(false),
        Err(e) => Err(format!("Inspect {}: {e}", path.display())),
    }
}

fn store(message: String) -> FlowError {
    FlowError::new(ErrorKind::Store, message)
}

fn valid_id(id: &KitId) -> Result<(), String> {
    KitPlatform::from_name(&id.platform)?;
    if !commit_sha(&id.git_commit) {
        return Err("Kit identity requires a 40-character lowercase commit".into());
    }
    Ok(())
}

fn valid_name(name: &str) -> bool {
    name.get(..40).is_some_and(commit_sha)
        && matches!(name.get(40..), Some("-linux-x64" | "-win-x64"))
}

#[derive(Deserialize, Serialize)]
struct Pending {
    before: Option<String>,
    after: String,
}

pub struct DiskKitStore {
    kits: PathBuf,
    downloads: PathBuf,
    _lock: File,
    staging: RefCell<HashMap<PathBuf, DirectoryIdentity>>,
}

impl DiskKitStore {
    /// `data` is the launcher's data directory; `downloads` is its cache's downloads directory.
    pub fn open(data: &Path, downloads: &Path) -> Result<Self, FlowError> {
        let kits = data.join("kits");
        fs::create_dir_all(&kits).map_err(|e| store(format!("Create kit store: {e}")))?;
        require_kind(&kits, true).map_err(store)?;
        let lock = try_lock(&kits.join("lock")).map_err(store)?;
        Ok(Self {
            kits,
            downloads: downloads.to_path_buf(),
            _lock: lock,
            staging: RefCell::default(),
        })
    }

    fn read_state(&self, name: &str) -> Result<Option<Vec<u8>>, String> {
        let path = self.kits.join(name);
        if !exists(&path)? {
            return Ok(None);
        }
        require_kind(&path, false)?;
        let file = File::open(path).map_err(|e| format!("Open kit state {name}: {e}"))?;
        read_limited(file, STATE_LIMIT)
            .map(Some)
            .map_err(|e| format!("Read kit state {name}: {e}"))
    }

    fn write_state(&self, name: &str, data: &[u8]) -> Result<(), String> {
        let path = self.kits.join(name);
        if exists(&path)? {
            require_kind(&path, false)?;
        }
        let mut file = tempfile::NamedTempFile::new_in(&self.kits)
            .map_err(|e| format!("Create kit state {name}: {e}"))?;
        file.write_all(data)
            .and_then(|()| file.as_file().sync_all())
            .map_err(|e| format!("Write kit state {name}: {e}"))?;
        file.persist(path)
            .map_err(|e| format!("Publish kit state {name}: {}", e.error))?;
        self.sync_dir()
    }

    fn sync_dir(&self) -> Result<(), String> {
        #[cfg(unix)]
        File::open(&self.kits)
            .and_then(|dir| dir.sync_all())
            .map_err(|e| format!("Sync kit store: {e}"))?;
        Ok(())
    }

    fn remove_state(&self, name: &str) -> Result<(), String> {
        let path = self.kits.join(name);
        if exists(&path)? {
            require_kind(&path, false)?;
            fs::remove_file(path).map_err(|e| format!("Remove kit state {name}: {e}"))?;
            self.sync_dir()?;
        }
        Ok(())
    }

    fn read_pointer(&self, file: &str) -> Result<Option<String>, String> {
        self.read_state(file)?
            .map(|bytes| {
                let name = std::str::from_utf8(&bytes)
                    .map_err(|_| format!("Invalid {file} kit pointer"))?;
                let name = name.strip_suffix('\n').unwrap_or(name);
                if !valid_name(name) {
                    return Err(format!("Invalid {file} kit pointer"));
                }
                require_kind(&self.kits.join(name), true)?;
                Ok(name.to_owned())
            })
            .transpose()
    }

    fn pending(&self) -> Result<Option<Pending>, String> {
        self.read_state("active.pending")?
            .map(|bytes| {
                let pending: Pending = serde_json::from_slice(&bytes)
                    .map_err(|e| format!("Invalid pending kit activation: {e}"))?;
                if !valid_name(&pending.after)
                    || pending
                        .before
                        .as_deref()
                        .is_some_and(|name| !valid_name(name))
                {
                    return Err("Invalid pending kit identity".into());
                }
                Ok(pending)
            })
            .transpose()
    }

    fn set_active(&self, name: Option<&str>) -> Result<(), String> {
        if let Some(name) = name {
            require_kind(&self.kits.join(name), true)?;
            let active = self.kits.join("active");
            if exists(&active)? {
                require_kind(&active, false)?;
            }
            self.write_state("active.tmp", format!("{name}\n").as_bytes())?;
            #[cfg(test)]
            crash_test_checkpoint(&self.kits, name);
            fs::rename(self.kits.join("active.tmp"), active)
                .map_err(|e| format!("Switch active kit: {e}"))?;
            self.sync_dir()
        } else {
            self.remove_state("active.tmp")?;
            self.remove_state("active")
        }
    }

    fn recover(&self) -> Result<(), String> {
        if let Some(pending) = self.pending()? {
            let current = self.read_pointer("active")?;
            if current.is_some()
                && current.as_deref() != Some(&pending.after)
                && current != pending.before
            {
                return Err("Interrupted activation does not match the active kit".into());
            }
            self.set_active(pending.before.as_deref())?;
            self.remove_state("active.pending")?;
        } else if exists(&self.kits.join("active.tmp"))? {
            // A prepared pointer is not a committed switch. If there was no old
            // pointer there is no active kit to preserve.
            self.read_pointer("active")?;
            self.remove_state("active.tmp")?;
        }
        Ok(())
    }

    fn activate_pointer(&self, id: &KitId) -> Result<KitHandle, String> {
        if self.pending()?.is_some() {
            return Err("A kit activation is already pending".into());
        }
        let name = id.dir_name();
        let handle = KitHandle {
            id: id.clone(),
            root: self.kits.join(&name),
        };
        let before = self.read_pointer("active")?;
        if before.as_deref() != Some(&name) {
            let journal = serde_json::to_vec(&Pending {
                before,
                after: name.clone(),
            })
            .map_err(|e| e.to_string())?;
            self.write_state("active.pending", &journal)?;
            self.set_active(Some(&name))?;
        }
        Ok(handle)
    }

    /// Complete a flow that used this store. A rejected game folder leaves the
    /// valid kit active; failures and cancellation after activation roll back.
    pub fn finish(&self, state: &FlowState) -> Result<(), FlowError> {
        if !matches!(
            state,
            FlowState::Ready { .. }
                | FlowState::Failed {
                    step: Step::CheckGame,
                    kind: ErrorKind::Game,
                    ..
                }
        ) {
            return self.rollback();
        }
        if self.pending().map_err(store)?.is_some() {
            let previous = self.kits.join("previous");
            if exists(&previous).map_err(store)? {
                require_kind(&previous, false).map_err(store)?;
            }
            // Committing the change and recording the prior kit are one rename.
            fs::rename(self.kits.join("active.pending"), previous).map_err(|e| {
                store(format!(
                    "Commit active kit and record the previous kit: {e}"
                ))
            })?;
            self.sync_dir().map_err(store)?;
        }
        Ok(())
    }

    fn remove_owned(&self, path: &Path, identity: DirectoryIdentity) -> Result<(), String> {
        if DirectoryIdentity::read(path)? != identity {
            return Err("Kit staging directory was replaced; leaving it untouched".into());
        }
        fs::remove_dir_all(path).map_err(|e| format!("Remove owned kit staging: {e}"))
    }

    fn saved_manifest(&self, id: &KitId) -> Result<Option<String>, String> {
        self.read_state(&format!(".verified-{}", id.dir_name()))?
            .map(|bytes| {
                let digest =
                    String::from_utf8(bytes).map_err(|_| "Invalid saved kit verification")?;
                if digest.len() != 64 || !crate::feed::lowercase_hex(&digest) {
                    return Err("Invalid saved kit verification".into());
                }
                Ok(digest)
            })
            .transpose()
    }
}

impl KitStore for DiskKitStore {
    fn repair(&self) -> Result<(), FlowError> {
        self.recover().map_err(store)
    }

    fn find(&self, id: &KitId) -> Result<Option<KitHandle>, FlowError> {
        valid_id(id).map_err(store)?;
        let root = self.kits.join(id.dir_name());
        let Some(digest) = self.saved_manifest(id).map_err(store)? else {
            return Ok(None);
        };
        if !exists(&root).map_err(store)? {
            return Ok(None);
        }
        checked_installed(&root, id, &CancelToken::new(), Some(&digest)).map_err(store)?;
        Ok(Some(KitHandle {
            id: id.clone(),
            root,
        }))
    }

    fn downloads_dir(&self, release: &Release) -> Result<PathBuf, FlowError> {
        if tag_channel(&release.tag) != Some(release.channel) || !commit_sha(&release.git_commit) {
            return Err(store("Invalid release cache identity".into()));
        }
        fs::create_dir_all(&self.downloads)
            .map_err(|e| store(format!("Create downloads directory: {e}")))?;
        require_kind(&self.downloads, true).map_err(store)?;
        let directory = self.downloads.join(&release.tag);
        fs::create_dir_all(&directory).map_err(|e| store(format!("Create release cache: {e}")))?;
        require_kind(&directory, true).map_err(store)?;
        let mut assets: Vec<_> = release
            .assets
            .iter()
            .map(|asset| (&asset.name, &asset.url, asset.size))
            .collect();
        assets.sort_unstable();
        let identity =
            serde_json::to_vec(&(&release.git_commit, assets)).map_err(|e| store(e.to_string()))?;
        let path = directory.join(format!("{:x}", Sha256::digest(identity)));
        fs::create_dir_all(&path).map_err(|e| store(format!("Create release asset cache: {e}")))?;
        require_kind(&path, true).map_err(store)?;
        Ok(path)
    }

    fn new_staging(&self, id: &KitId) -> Result<Staging, FlowError> {
        valid_id(id).map_err(store)?;
        let dir = tempfile::Builder::new()
            .prefix(".staging-")
            .tempdir_in(&self.kits)
            .map_err(|e| store(format!("Create kit staging: {e}")))?;
        let identity = DirectoryIdentity::read(dir.path()).map_err(store)?;
        let path = dir.keep();
        self.staging.borrow_mut().insert(path.clone(), identity);
        Ok(Staging { path })
    }

    fn discard_staging(&self, staging: Staging) {
        if let Some(identity) = self.staging.borrow_mut().remove(&staging.path) {
            let _ = self.remove_owned(&staging.path, identity);
        }
    }

    fn activate(&self, staging: Staging, id: &KitId) -> Result<KitHandle, FlowError> {
        let identity = self
            .staging
            .borrow_mut()
            .remove(&staging.path)
            .ok_or_else(|| store("This process did not create that staging directory".into()))?;
        let result = (|| {
            valid_id(id)?;
            if DirectoryIdentity::read(&staging.path)? != identity {
                return Err("Kit staging directory was replaced".into());
            }
            let root = self.kits.join(id.dir_name());
            let cancel = CancelToken::new();
            let digest = checked_installed(&staging.path, id, &cancel, None)?;
            if exists(&root)? {
                checked_installed(&root, id, &cancel, Some(&digest))?;
                self.remove_owned(&staging.path, identity)?;
            } else {
                // Cooperating launchers hold the same lock; do not overwrite even an empty directory.
                publish_directory(&staging.path, &root)?;
                self.sync_dir()?;
            }
            self.write_state(&format!(".verified-{}", id.dir_name()), digest.as_bytes())?;
            self.activate_pointer(id)
        })();
        if result.is_err() {
            let _ = self.remove_owned(&staging.path, identity);
        }
        result.map_err(store)
    }

    fn activate_existing(&self, id: &KitId) -> Result<KitHandle, FlowError> {
        valid_id(id).map_err(store)?;
        let root = self.kits.join(id.dir_name());
        if self.saved_manifest(id).map_err(store)?.is_none() {
            return Err(store("Kit has no saved verification".into()));
        }
        require_kind(&root, true).map_err(store)?;
        self.activate_pointer(id).map_err(store)
    }

    fn rollback(&self) -> Result<(), FlowError> {
        self.recover().map_err(store)
    }
}

impl Drop for DiskKitStore {
    fn drop(&mut self) {
        for (path, identity) in self.staging.take() {
            let _ = self.remove_owned(&path, identity);
        }
    }
}

/// Wires the real collaborators and records the terminal flow result before
/// emitting `Finished`. Keep one feed around across runs to reuse ETags.
pub fn run_kit_flow(
    feed: &GitHubFeed,
    disk: &DiskKitStore,
    runner: &dyn BuildRunner,
    config: &FlowConfig,
    events: &mut dyn FnMut(&Event),
    cancel: &CancelToken,
) -> FlowState {
    if config.platform != KitPlatform::running().name() {
        let failed = FlowState::Failed {
            step: Step::Resolve,
            kind: ErrorKind::Verify,
            message: format!(
                "Kit platform {:?} does not match the running launcher",
                config.platform
            ),
        };
        events(&Event::Finished(failed.clone()));
        return failed;
    }
    let flow = Flow {
        feed,
        downloader: &KitDownloader::default(),
        verifier: &ArchiveKitVerifier,
        store: disk,
        runner,
    };
    let result = flow.run(
        config,
        &mut |event| {
            if !matches!(event, Event::Finished(_)) {
                events(event);
            }
        },
        cancel,
    );
    let result = match disk.finish(&result) {
        Ok(()) => result,
        Err(error) => FlowState::Failed {
            step: Step::Activate,
            kind: error.kind,
            message: error.message,
        },
    };
    events(&Event::Finished(result.clone()));
    result
}

#[cfg(target_os = "linux")]
fn publish_directory(source: &Path, destination: &Path) -> Result<(), String> {
    use std::ffi::{c_char, c_int, c_uint, CString};
    use std::os::unix::ffi::OsStrExt;
    unsafe extern "C" {
        fn renameat2(
            oldfd: c_int,
            old: *const c_char,
            newfd: c_int,
            new: *const c_char,
            flags: c_uint,
        ) -> c_int;
    }
    let source = CString::new(source.as_os_str().as_bytes()).map_err(|e| e.to_string())?;
    let destination =
        CString::new(destination.as_os_str().as_bytes()).map_err(|e| e.to_string())?;
    // Both paths are live C strings; AT_FDCWD and RENAME_NOREPLACE do not replace existing entries.
    if unsafe { renameat2(-100, source.as_ptr(), -100, destination.as_ptr(), 1) } == 0 {
        Ok(())
    } else {
        Err(format!(
            "Publish verified kit: {}",
            io::Error::last_os_error()
        ))
    }
}

#[cfg(not(target_os = "linux"))]
fn publish_directory(source: &Path, destination: &Path) -> Result<(), String> {
    fs::rename(source, destination).map_err(|e| format!("Publish verified kit: {e}"))
}

#[derive(Clone, Copy, Eq, PartialEq)]
struct DirectoryIdentity(u64, u64);

#[cfg(test)]
fn crash_test_checkpoint(kits: &Path, name: &str) {
    if std::env::var("FO2_KIT_STOP_BEFORE_RENAME").as_deref() == Ok(name) {
        fs::write(kits.join("child.ready"), "").unwrap();
        std::thread::park_timeout(std::time::Duration::from_secs(30));
    }
}

impl DirectoryIdentity {
    #[cfg(unix)]
    fn read(path: &Path) -> Result<Self, String> {
        use std::os::unix::fs::MetadataExt;
        require_kind(path, true)?;
        let meta = path
            .symlink_metadata()
            .map_err(|e| format!("Inspect staging identity: {e}"))?;
        if is_link(&meta) || !meta.is_dir() {
            return Err("Kit staging directory was replaced".into());
        }
        Ok(Self(meta.dev(), meta.ino()))
    }

    #[cfg(windows)]
    fn read(path: &Path) -> Result<Self, String> {
        use std::os::windows::{
            fs::OpenOptionsExt,
            io::{AsRawHandle, RawHandle},
        };
        #[link(name = "kernel32")]
        unsafe extern "system" {
            fn GetFileInformationByHandle(handle: RawHandle, info: *mut [u32; 13]) -> i32;
        }
        const FILE_FLAG_BACKUP_SEMANTICS: u32 = 0x0200_0000;
        const FILE_FLAG_OPEN_REPARSE_POINT: u32 = 0x0020_0000;
        let dir = OpenOptions::new()
            .access_mode(0)
            .custom_flags(FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT)
            .open(path)
            .map_err(|e| format!("Inspect staging identity: {e}"))?;
        // BY_HANDLE_FILE_INFORMATION is 13 consecutive DWORDs (FILETIMEs are pairs).
        let mut info = [0; 13];
        if unsafe { GetFileInformationByHandle(dir.as_raw_handle(), &mut info) } == 0 {
            return Err(format!(
                "Inspect staging identity: {}",
                io::Error::last_os_error()
            ));
        }
        if info[0] & (0x10 | 0x400) != 0x10 {
            return Err("Kit staging is not a plain directory".into());
        }
        Ok(Self(
            u64::from(info[7]),
            u64::from(info[11]) << 32 | u64::from(info[12]),
        ))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::{
        process::Command,
        time::{Duration, Instant},
    };

    fn setup(root: &Path) -> (DiskKitStore, KitId, KitId) {
        let store = DiskKitStore::open(root, &root.join("downloads")).unwrap();
        let id = |c: &str| KitId {
            git_commit: c.repeat(40),
            platform: "linux-x64".into(),
        };
        (store, id("a"), id("b"))
    }

    #[test]
    #[ignore = "child process for crash recovery"]
    fn active_rename_child() {
        let root = std::env::var_os("FO2_KIT_CRASH_ROOT").unwrap();
        let (store, first, second) = setup(Path::new(&root));
        for id in [&first, &second] {
            let staged = store.new_staging(id).unwrap();
            fs::write(
                staged.path.join("manifest.json"),
                serde_json::json!({
                    "git_commit": id.git_commit, "platform": id.platform,
                    "kit_version": 1, "dry_run": false, "files": {},
                })
                .to_string(),
            )
            .unwrap();
            store.activate(staged, id).unwrap();
            store
                .finish(&FlowState::Ready { exe: "test".into() })
                .unwrap();
        }
    }

    #[test]
    fn killed_between_pointer_renames_repairs_active_and_clears_the_journal() {
        let root = tempfile::tempdir().unwrap();
        let second = format!("{}-linux-x64", "b".repeat(40));
        let mut child = Command::new(std::env::current_exe().unwrap())
            .args(["--exact", "kits::tests::active_rename_child", "--ignored"])
            .env("FO2_KIT_CRASH_ROOT", root.path())
            .env("FO2_KIT_STOP_BEFORE_RENAME", &second)
            .spawn()
            .unwrap();
        let kits = root.path().join("kits");
        let deadline = Instant::now() + Duration::from_secs(10);
        while !kits.join("child.ready").exists() {
            assert!(
                child.try_wait().unwrap().is_none(),
                "activation child exited before the rename"
            );
            if Instant::now() > deadline {
                let _ = child.kill();
                let _ = child.wait();
                panic!("activation child did not reach the rename");
            }
            std::thread::sleep(Duration::from_millis(10));
        }
        assert_eq!(
            fs::read_to_string(kits.join("active.tmp")).unwrap().trim(),
            second
        );
        child.kill().unwrap();
        child.wait().unwrap();
        let (store, first, second) = setup(root.path());
        store.repair().unwrap();
        assert_eq!(
            store.read_pointer("active").unwrap(),
            Some(first.dir_name())
        );
        assert!(!kits.join("active.tmp").exists());
        assert!(!kits.join("active.pending").exists());
        assert!(store.find(&second).unwrap().is_some());
    }
}
