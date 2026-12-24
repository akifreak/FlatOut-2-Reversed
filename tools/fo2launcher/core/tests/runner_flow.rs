//! `flow` against fakes of every trait (no network, no process), and the headless install.

use std::cell::RefCell;
use std::path::{Path, PathBuf};

use fo2launcher_core::flow::*;
use fo2launcher_core::play::game_exe_path;

const COMMIT: &str = "0123456789abcdef0123456789abcdef01234567";

fn release() -> Release {
    Release {
        tag: "nightly-20261222-0123456".into(),
        channel: Channel::Nightly,
        fell_back: true,
        git_commit: COMMIT.into(),
        kit_release: None,
        launcher_assets: Vec::new(),
        page_url: String::new(),
        assets: vec![
            Asset {
                name: "kit.tar.xz".into(),
                url: "u1".into(),
                size: 100,
            },
            Asset {
                name: "SHA256SUMS".into(),
                url: "u2".into(),
                size: 10,
            },
        ],
    }
}

struct Feed(Result<Release, FlowError>);
impl FeedSource for Feed {
    fn resolve(&self, _: &ReleaseRequest, _: &CancelToken) -> Result<Release, FlowError> {
        self.0.clone()
    }
}

#[derive(Default)]
struct Downloader {
    cancel_on_first: Option<CancelToken>,
}
impl fo2launcher_core::flow::Downloader for Downloader {
    fn download(
        &self,
        asset: &Asset,
        _dest: &Path,
        progress: &mut dyn FnMut(u64, Option<u64>),
        _: &CancelToken,
    ) -> Result<(), FlowError> {
        progress(0, Some(asset.size));
        progress(asset.size, Some(asset.size));
        if let Some(t) = &self.cancel_on_first {
            t.cancel();
            return Err(FlowError::cancelled());
        }
        Ok(())
    }
}

struct Verifier(Result<(), FlowError>);
impl KitVerifier for Verifier {
    fn needed_assets(&self, release: &Release, _: &KitId) -> Result<Vec<Asset>, FlowError> {
        Ok(release.assets.clone())
    }
    fn verify_and_extract(
        &self,
        _: &Release,
        _: &KitId,
        _: &Path,
        _: &Staging,
        _: &CancelToken,
    ) -> Result<(), FlowError> {
        self.0.clone()
    }
}

#[derive(Default)]
struct Store {
    calls: RefCell<Vec<String>>,
    existing: bool,
}
impl Store {
    fn log(&self, s: &str) {
        self.calls.borrow_mut().push(s.to_string());
    }
    fn calls(&self) -> Vec<String> {
        self.calls.borrow().clone()
    }
}
impl KitStore for Store {
    fn repair(&self) -> Result<(), FlowError> {
        self.log("repair");
        Ok(())
    }
    fn find(&self, id: &KitId) -> Result<Option<KitHandle>, FlowError> {
        self.log("find");
        Ok(self.existing.then(|| KitHandle {
            id: id.clone(),
            root: PathBuf::from("kit"),
        }))
    }
    fn downloads_dir(&self, _: &Release) -> Result<PathBuf, FlowError> {
        Ok(PathBuf::from("dl"))
    }
    fn new_staging(&self, _: &KitId) -> Result<Staging, FlowError> {
        self.log("staging");
        Ok(Staging {
            path: PathBuf::from("stage"),
        })
    }
    fn discard_staging(&self, _: Staging) {
        self.log("discard");
    }
    fn activate(&self, _: Staging, id: &KitId) -> Result<KitHandle, FlowError> {
        self.log("activate");
        Ok(KitHandle {
            id: id.clone(),
            root: PathBuf::from("kit"),
        })
    }
    fn activate_existing(&self, id: &KitId) -> Result<KitHandle, FlowError> {
        self.log("activate_existing");
        Ok(KitHandle {
            id: id.clone(),
            root: PathBuf::from("kit"),
        })
    }
    fn rollback(&self) -> Result<(), FlowError> {
        self.log("rollback");
        Ok(())
    }
}

struct Runner {
    check: RunResult,
    build: RunResult,
    /// Creates the installed game, as a real build would.
    install_to: Option<PathBuf>,
    cancel_in_build: bool,
}
fn result(outcome: Outcome, code: i32, message: &str) -> RunResult {
    RunResult {
        outcome,
        exit_code: code,
        message: message.into(),
    }
}
impl Runner {
    fn good(out: &Path) -> Runner {
        Runner {
            check: result(Outcome::Success, 0, "FlatOut2.exe 2.1.0.9"),
            build: result(Outcome::Success, 0, "finished"),
            install_to: Some(out.to_path_buf()),
            cancel_in_build: false,
        }
    }
}
impl BuildRunner for Runner {
    fn check_game(&self, _: &KitHandle, _: &Path, _: &CancelToken) -> Result<RunResult, FlowError> {
        Ok(self.check.clone())
    }
    fn build(
        &self,
        _: &KitHandle,
        _: &BuildPaths,
        on_progress: &mut dyn FnMut(&BuildProgress),
        cancel: &CancelToken,
    ) -> Result<RunResult, FlowError> {
        on_progress(&BuildProgress {
            stage: "lift".into(),
            percent: Some(10),
            message: "lifting".into(),
            heartbeat_seconds: None,
        });
        if self.cancel_in_build {
            cancel.cancel();
        }
        if let Some(out) = &self.install_to {
            std::fs::create_dir_all(out).unwrap();
            std::fs::write(game_exe_path(out), b"x").unwrap();
        }
        Ok(self.build.clone())
    }
}

struct Rig {
    feed: Feed,
    downloader: Downloader,
    verifier: Verifier,
    store: Store,
    runner: Runner,
    out: tempfile::TempDir,
}
impl Rig {
    fn new() -> Rig {
        let out = tempfile::tempdir().unwrap();
        Rig {
            feed: Feed(Ok(release())),
            downloader: Downloader::default(),
            verifier: Verifier(Ok(())),
            store: Store::default(),
            runner: Runner::good(out.path()),
            out,
        }
    }
    fn cfg(&self) -> FlowConfig {
        FlowConfig {
            request: ReleaseRequest {
                channel: None,
                tag: None,
            },
            platform: "linux-x64".into(),
            game: PathBuf::from("game"),
            work: PathBuf::from("work"),
            out: self.out.path().to_path_buf(),
        }
    }
    fn run(&self, cancel: &CancelToken) -> (FlowState, Vec<Event>) {
        let flow = Flow {
            feed: &self.feed,
            downloader: &self.downloader,
            verifier: &self.verifier,
            store: &self.store,
            runner: &self.runner,
        };
        let mut events = Vec::new();
        let state = flow.run(&self.cfg(), &mut |e| events.push(e.clone()), cancel);
        (state, events)
    }
}

fn steps(events: &[Event]) -> Vec<Step> {
    events
        .iter()
        .filter_map(|e| {
            if let Event::StepStarted(s) = e {
                Some(*s)
            } else {
                None
            }
        })
        .collect()
}

#[test]
fn the_happy_path_visits_every_step_in_order() {
    let rig = Rig::new();
    let (state, events) = rig.run(&CancelToken::new());
    assert_eq!(
        state,
        FlowState::Ready {
            exe: game_exe_path(rig.out.path())
        }
    );
    assert_eq!(
        steps(&events),
        [
            Step::Resolve,
            Step::Download,
            Step::Verify,
            Step::Activate,
            Step::CheckGame,
            Step::Build,
            Step::Ready
        ]
    );
    assert!(events.contains(&Event::Resolved {
        tag: "nightly-20261222-0123456".into(),
        channel: Channel::Nightly,
        fell_back: true
    }));
    assert!(events
        .iter()
        .any(|e| matches!(e, Event::Downloading { asset, .. } if asset == "kit.tar.xz")));
    assert!(events
        .iter()
        .any(|e| matches!(e, Event::GameChecked { ok: true, .. })));
    assert!(events
        .iter()
        .any(|e| matches!(e, Event::Build(p) if p.stage == "lift")));
    assert_eq!(events.last(), Some(&Event::Finished(state)));
    assert_eq!(rig.store.calls(), ["repair", "find", "staging", "activate"]);
}

#[test]
fn an_existing_kit_is_reused_without_download_or_verify() {
    let mut rig = Rig::new();
    rig.store.existing = true;
    rig.downloader.cancel_on_first = Some(CancelToken::new()); // would fail if called
    let (state, events) = rig.run(&CancelToken::new());
    assert!(matches!(state, FlowState::Ready { .. }));
    assert_eq!(
        steps(&events),
        [
            Step::Resolve,
            Step::Activate,
            Step::CheckGame,
            Step::Build,
            Step::Ready
        ]
    );
    assert!(events.iter().any(|e| matches!(e, Event::KitReused { .. })));
    assert_eq!(rig.store.calls(), ["repair", "find", "activate_existing"]);
}

#[test]
fn a_failed_check_discards_the_staging_and_names_the_check() {
    let mut rig = Rig::new();
    rig.verifier = Verifier(Err(FlowError::new(
        ErrorKind::Verify,
        "SHA-256 of the archive does not match",
    )));
    let (state, _) = rig.run(&CancelToken::new());
    assert_eq!(
        state,
        FlowState::Failed {
            step: Step::Verify,
            kind: ErrorKind::Verify,
            message: "SHA-256 of the archive does not match".into()
        }
    );
    assert_eq!(rig.store.calls(), ["repair", "find", "staging", "discard"]);
}

#[test]
fn a_rejected_game_folder_keeps_the_new_kit() {
    let mut rig = Rig::new();
    rig.runner.check = result(Outcome::Problem, 1, "FlatOut2.exe is not version 2.1.0.9");
    let (state, events) = rig.run(&CancelToken::new());
    assert_eq!(
        state,
        FlowState::Failed {
            step: Step::CheckGame,
            kind: ErrorKind::Game,
            message: "FlatOut2.exe is not version 2.1.0.9".into()
        }
    );
    assert!(events
        .iter()
        .any(|e| matches!(e, Event::GameChecked { ok: false, .. })));
    assert!(!rig.store.calls().contains(&"rollback".to_string()));
}

#[test]
fn a_failed_build_rolls_back_to_the_previous_kit() {
    let mut rig = Rig::new();
    rig.runner.build = result(Outcome::Problem, 1, "clang failed");
    rig.runner.install_to = None;
    let (state, _) = rig.run(&CancelToken::new());
    assert_eq!(
        state,
        FlowState::Failed {
            step: Step::Build,
            kind: ErrorKind::Build,
            message: "clang failed".into()
        }
    );
    assert_eq!(
        rig.store.calls().last().map(String::as_str),
        Some("rollback")
    );

    rig.runner.build = result(
        Outcome::Unexpected,
        3,
        "The builder stopped unexpectedly (exit code 3)",
    );
    let (state, _) = rig.run(&CancelToken::new());
    assert!(matches!(
        state,
        FlowState::Failed {
            step: Step::Build,
            ..
        }
    ));
}

#[test]
fn a_cancelled_build_is_cancelled_and_rolls_back() {
    let mut rig = Rig::new();
    rig.runner.build = result(
        Outcome::Interrupted,
        130,
        "interrupted; run again to resume",
    );
    rig.runner.cancel_in_build = true;
    rig.runner.install_to = None;
    let cancel = CancelToken::new();
    let (state, events) = rig.run(&cancel);
    assert_eq!(state, FlowState::Cancelled { step: Step::Build });
    assert_eq!(
        events.last(),
        Some(&Event::Finished(FlowState::Cancelled { step: Step::Build }))
    );
    assert_eq!(
        rig.store.calls().last().map(String::as_str),
        Some("rollback")
    );

    // an interrupted builder nobody asked to stop is a failure, not a cancel
    rig.runner.cancel_in_build = false;
    let (state, _) = rig.run(&CancelToken::new());
    assert!(matches!(
        state,
        FlowState::Failed {
            step: Step::Build,
            ..
        }
    ));
}

#[test]
fn cancelling_before_a_step_and_during_the_download() {
    let rig = Rig::new();
    let cancel = CancelToken::new();
    cancel.cancel();
    let (state, _) = rig.run(&cancel);
    assert_eq!(
        state,
        FlowState::Cancelled {
            step: Step::Resolve
        }
    );

    let mut rig = Rig::new();
    rig.downloader.cancel_on_first = Some(CancelToken::new());
    let (state, _) = rig.run(&CancelToken::new());
    assert_eq!(
        state,
        FlowState::Cancelled {
            step: Step::Download
        }
    );
    assert!(!rig.store.calls().contains(&"rollback".to_string())); // nothing was activated
}

#[test]
fn bad_data_from_the_feed_is_refused() {
    let mut rig = Rig::new();
    let mut bad = release();
    bad.git_commit = "0123456".into();
    rig.feed = Feed(Ok(bad));
    let (state, _) = rig.run(&CancelToken::new());
    assert!(matches!(
        state,
        FlowState::Failed {
            step: Step::Resolve,
            kind: ErrorKind::Verify,
            ..
        }
    ));

    for name in ["../evil", "a/b", "a\\b", "..", "c:x", ""] {
        let mut rig = Rig::new();
        let mut bad = release();
        bad.assets[0].name = name.into();
        rig.feed = Feed(Ok(bad));
        let (state, _) = rig.run(&CancelToken::new());
        assert!(
            matches!(
                state,
                FlowState::Failed {
                    step: Step::Download,
                    kind: ErrorKind::Verify,
                    ..
                }
            ),
            "{name:?}"
        );
    }

    let mut rig = Rig::new();
    rig.feed = Feed(Err(FlowError::new(ErrorKind::Network, "rate limit")));
    let (state, _) = rig.run(&CancelToken::new());
    assert!(matches!(
        state,
        FlowState::Failed {
            step: Step::Resolve,
            kind: ErrorKind::Network,
            ..
        }
    ));
}

#[test]
fn a_build_without_the_game_is_a_failure() {
    let mut rig = Rig::new();
    rig.runner.install_to = None;
    let (state, _) = rig.run(&CancelToken::new());
    assert!(matches!(
        state,
        FlowState::Failed {
            step: Step::Build,
            kind: ErrorKind::Game,
            ..
        }
    ));
}

// ---- headless ---------------------------------------------------------------------------------------------

fn strings(list: &[&str]) -> Vec<String> {
    list.iter().map(|s| s.to_string()).collect()
}

#[test]
fn headless_arguments() {
    let a = parse_headless_args(&strings(&[
        "--headless-install",
        "--channel",
        "nightly",
        "--release",
        "nightly-20261222-0123456",
        "--game",
        "/spiele/Fl\u{f6}ut 2",
        "--data-dir=/tmp/d",
    ]))
    .unwrap();
    assert_eq!(a.channel, Some(Channel::Nightly));
    assert_eq!(a.release.as_deref(), Some("nightly-20261222-0123456"));
    assert_eq!(a.game, PathBuf::from("/spiele/Fl\u{f6}ut 2"));
    assert_eq!(a.data_dir, Some(PathBuf::from("/tmp/d")));
    assert_eq!(
        a.request(),
        ReleaseRequest {
            channel: Some(Channel::Nightly),
            tag: a.release.clone()
        }
    );

    let a = parse_headless_args(&strings(&["--game", "g"])).unwrap();
    assert_eq!(a.channel, None);
    for bad in [
        vec!["--channel", "beta", "--game", "g"],
        vec!["--channel"],
        vec!["--channel", "--game", "g"],
        vec!["--release", "x"],
        vec!["--game", "g", "--bogus", "1"],
    ] {
        assert!(parse_headless_args(&strings(&bad)).is_err(), "{bad:?}");
    }
}

#[test]
fn headless_install_prints_progress_and_exits_0_or_1() {
    let rig = Rig::new();
    let flow = Flow {
        feed: &rig.feed,
        downloader: &rig.downloader,
        verifier: &rig.verifier,
        store: &rig.store,
        runner: &rig.runner,
    };
    let mut out = Vec::new();
    let code =
        fo2launcher_core::flow::headless_install(&flow, &rig.cfg(), &CancelToken::new(), &mut out);
    let text = String::from_utf8(out).unwrap();
    assert_eq!(code, 0, "{text}");
    assert!(text.contains("[launcher] release nightly-20261222-0123456 on the nightly channel (no stable release exists yet)"));
    assert!(text.contains("download kit.tar.xz"));
    assert!(text.contains("build lift 10% lifting"));
    assert!(text
        .trim_end()
        .lines()
        .last()
        .unwrap()
        .starts_with("[launcher] ready: "));

    let mut rig = Rig::new();
    rig.runner.build = result(Outcome::Problem, 1, "clang failed");
    let flow = Flow {
        feed: &rig.feed,
        downloader: &rig.downloader,
        verifier: &rig.verifier,
        store: &rig.store,
        runner: &rig.runner,
    };
    let mut out = Vec::new();
    let code =
        fo2launcher_core::flow::headless_install(&flow, &rig.cfg(), &CancelToken::new(), &mut out);
    assert_eq!(code, 1);
    assert!(String::from_utf8(out)
        .unwrap()
        .contains("failed at build: clang failed"));
}
