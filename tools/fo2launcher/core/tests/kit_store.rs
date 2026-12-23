use fo2launcher_core::flow::{ErrorKind, FlowState, KitId, KitStore, Step};
use fo2launcher_core::kits::DiskKitStore;
use serde_json::json;
use sha2::{Digest, Sha256};
use std::fs;
use std::path::Path;
use std::process::{Child, Command};
use std::time::{Duration, Instant};

fn id(digit: char) -> KitId {
    KitId {
        git_commit: digit.to_string().repeat(40),
        platform: "linux-x64".into(),
    }
}

fn stage(store: &DiskKitStore, id: &KitId) -> fo2launcher_core::flow::Staging {
    let staging = store.new_staging(id).unwrap();
    fs::write(staging.path.join("payload"), "kit").unwrap();
    let manifest = json!({
        "kit_version": 1, "platform": id.platform, "git_commit": id.git_commit, "dry_run": false,
        "files": {"payload": format!("{:x}", Sha256::digest(b"kit"))},
    });
    fs::write(
        staging.path.join("manifest.json"),
        serde_json::to_vec(&manifest).unwrap(),
    )
    .unwrap();
    staging
}

fn ready() -> FlowState {
    FlowState::Ready { exe: "game".into() }
}

fn pointer(root: &Path) -> String {
    fs::read_to_string(root.join("kits/active"))
        .unwrap()
        .trim_end()
        .to_owned()
}

#[test]
fn idempotent_activation_and_rollback_keep_verified_directories() {
    let tmp = tempfile::tempdir().unwrap();
    let root = tmp.path();
    let downloads = root.join("downloads");
    let first = id('a');
    let second = id('b');
    let store = DiskKitStore::open(root, &downloads).unwrap();
    assert!(store.find(&first).unwrap().is_none());
    store.activate(stage(&store, &first), &first).unwrap();
    store.finish(&ready()).unwrap();
    let handle = store.find(&first).unwrap().unwrap();
    let identical = stage(&store, &first);
    let staged_path = identical.path.clone();
    assert_eq!(store.activate(identical, &first).unwrap(), handle);
    assert!(!staged_path.exists());
    assert_eq!(store.activate_existing(&first).unwrap(), handle);
    store.activate(stage(&store, &second), &second).unwrap();
    assert_eq!(pointer(root), second.dir_name());
    store
        .finish(&FlowState::Failed {
            step: Step::Build,
            kind: ErrorKind::Build,
            message: "builder failed".into(),
        })
        .unwrap();
    assert_eq!(pointer(root), first.dir_name());
    assert!(store.find(&second).unwrap().is_some());
    store.activate_existing(&second).unwrap();
    store
        .finish(&FlowState::Cancelled { step: Step::Build })
        .unwrap();
    assert_eq!(pointer(root), first.dir_name());
    store.activate_existing(&second).unwrap();
    store.finish(&ready()).unwrap();
    assert_eq!(pointer(root), second.dir_name());
    let previous: serde_json::Value =
        serde_json::from_slice(&fs::read(root.join("kits/previous")).unwrap()).unwrap();
    assert_eq!(previous["before"], first.dir_name());
    fs::write(handle.root.join("payload"), b"modified").unwrap();
    assert!(store
        .find(&first)
        .unwrap_err()
        .message
        .contains("SHA-256 mismatch"));
}

#[test]
fn failed_first_activation_and_unowned_staging() {
    let tmp = tempfile::tempdir().unwrap();
    let store = DiskKitStore::open(tmp.path(), &tmp.path().join("downloads")).unwrap();
    let first = id('a');
    store.activate(stage(&store, &first), &first).unwrap();
    store.rollback().unwrap();
    assert!(!tmp.path().join("kits/active").exists());
    let unowned = tmp.path().join("kits/.staging-unowned");
    fs::create_dir(&unowned).unwrap();
    store.discard_staging(fo2launcher_core::flow::Staging {
        path: unowned.clone(),
    });
    assert!(unowned.is_dir());
    assert!(store
        .activate(
            fo2launcher_core::flow::Staging {
                path: unowned.clone()
            },
            &id('b')
        )
        .is_err());
    assert!(unowned.is_dir());
}

#[test]
fn symlink_planted_at_staging_path_is_never_followed_or_removed() {
    let tmp = tempfile::tempdir().unwrap();
    let store = DiskKitStore::open(tmp.path(), &tmp.path().join("downloads")).unwrap();
    let staged = stage(&store, &id('a'));
    let victim = tmp.path().join("victim");
    fs::create_dir(&victim).unwrap();
    fs::write(victim.join("keep"), "keep").unwrap();
    fs::remove_dir_all(&staged.path).unwrap();
    #[cfg(unix)]
    std::os::unix::fs::symlink(&victim, &staged.path).unwrap();
    #[cfg(windows)]
    match std::os::windows::fs::symlink_dir(&victim, &staged.path) {
        Ok(()) => {}
        Err(symlink_error) => {
            // Junctions need no symbolic-link privilege; Wine's cmd may lack mklink.
            let result = Command::new("cmd.exe")
                .args(["/C", "mklink", "/J"])
                .arg(&staged.path)
                .arg(&victim)
                .output()
                .unwrap();
            if !result.status.success() {
                eprintln!("Windows staging link check skipped: symlink denied ({symlink_error}); junction creation failed");
                return;
            }
        }
    }
    let path = staged.path.clone();
    assert!(store.activate(staged, &id('a')).is_err());
    assert!(path.symlink_metadata().is_ok());
    assert_eq!(fs::read(victim.join("keep")).unwrap(), b"keep");
    assert!(!tmp.path().join("kits/active").exists());
}

fn lock_child(root: &Path) -> Child {
    Command::new(std::env::current_exe().unwrap())
        .args([
            "--exact",
            "kit_store_subprocess",
            "--ignored",
            "--nocapture",
        ])
        .env("FO2_KIT_CHILD_ROOT", root)
        .spawn()
        .unwrap()
}

fn wait_ready(root: &Path, child: &mut Child) {
    let deadline = Instant::now() + Duration::from_secs(10);
    while !root.join("child.ready").exists() {
        assert!(
            child.try_wait().unwrap().is_none(),
            "kit store subprocess exited before its checkpoint"
        );
        if Instant::now() >= deadline {
            let _ = child.kill();
            let _ = child.wait();
            panic!("kit store subprocess did not reach its checkpoint");
        }
        std::thread::sleep(Duration::from_millis(10));
    }
}

#[test]
fn two_processes_race_for_the_store_lock() {
    let tmp = tempfile::tempdir().unwrap();
    let root = tmp.path();
    let mut child = lock_child(root);
    wait_ready(root, &mut child);
    assert!(DiskKitStore::open(root, &root.join("downloads"))
        .err()
        .unwrap()
        .message
        .contains("lock"));
    child.kill().unwrap();
    child.wait().unwrap();
    DiskKitStore::open(root, &root.join("downloads")).unwrap();
}

#[test]
#[ignore = "child process for kit store locking tests"]
fn kit_store_subprocess() {
    let root = std::env::var_os("FO2_KIT_CHILD_ROOT").unwrap();
    let root = Path::new(&root);
    let _store = DiskKitStore::open(root, &root.join("downloads")).unwrap();
    fs::write(root.join("child.ready"), "").unwrap();
    std::thread::park_timeout(Duration::from_secs(30));
}
