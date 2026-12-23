//! The runner against `fake_builder.py`, started through the same code path as the real builder: interpreter, `-I`,
//! script, arguments; no shell, no window. Twins of `launcher/tests/runner_test.cpp`.
//!
//! `FO2_TEST_PYTHON` / `FO2_TEST_FAKE` in the environment override the interpreter and the script (Windows binaries
//! built elsewhere and run under Wine).

use std::ffi::OsString;
use std::path::{Path, PathBuf};
use std::time::{Duration, Instant};

use fo2launcher_core::flow::{
    BuildPaths, BuildRunner, CancelToken, ErrorKind, KitHandle, KitId, Outcome,
};
use fo2launcher_core::progress::Kind;
use fo2launcher_core::runner::{
    builder_argv, new_stop_file, run, ProcessBuildRunner, RunReport, RunSpec,
};

fn python() -> PathBuf {
    match std::env::var_os("FO2_TEST_PYTHON") {
        Some(p) if !p.is_empty() => PathBuf::from(p),
        _ => PathBuf::from(if cfg!(windows) { "python" } else { "python3" }),
    }
}

fn fake() -> PathBuf {
    match std::env::var_os("FO2_TEST_FAKE") {
        Some(p) if !p.is_empty() => PathBuf::from(p),
        _ => Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("tests")
            .join("fake_builder.py"),
    }
}

fn spec_with(scenario: &str, args: &[&str]) -> RunSpec {
    let args: Vec<OsString> = args.iter().map(OsString::from).collect();
    let mut spec = RunSpec::new(builder_argv(&python(), &fake(), &args));
    spec.env.push(("FO2_FAKE_SCENARIO".into(), scenario.into()));
    spec
}

fn build_spec(scenario: &str) -> RunSpec {
    spec_with(
        scenario,
        &[
            "--game", "game dir", "--out", "out dir", "--work", "work dir",
        ],
    )
}

fn scratch(prefix: &str) -> tempfile::TempDir {
    tempfile::Builder::new().prefix(prefix).tempdir().unwrap()
}

/// A spec whose stop file lives under a scratch work dir.
fn spec_with_stop(scenario: &str, work: &Path) -> (RunSpec, PathBuf) {
    let stop = new_stop_file(work).unwrap();
    let mut spec = spec_with(
        scenario,
        &[
            "--game",
            "g",
            "--out",
            "o",
            "--work",
            &work.to_string_lossy(),
            "--stop-file",
            &stop.to_string_lossy(),
        ],
    );
    spec.stop_file = Some(stop.clone());
    (spec, stop)
}

fn run_plain(spec: &RunSpec) -> RunReport {
    run(spec, &mut |_| {}, &CancelToken::new(), &CancelToken::new()).unwrap()
}

/// Run on a thread; `act` gets the tokens and the line count once the builder is in stage `lift`.
fn run_and_cancel(
    spec: RunSpec,
    act: impl FnOnce(&CancelToken, &CancelToken) + Send + 'static,
) -> (RunReport, Duration) {
    let cancel = CancelToken::new();
    let kill = CancelToken::new();
    let (c2, k2) = (cancel.clone(), kill.clone());
    let (tx, rx) = std::sync::mpsc::channel::<()>();
    let actor = std::thread::spawn(move || {
        if rx.recv_timeout(Duration::from_secs(20)).is_ok() {
            act(&c2, &k2);
        }
    });
    let start = Instant::now();
    let mut announced = false;
    let report = run(
        &spec,
        &mut |line| {
            if !announced && line.stage == "lift" {
                announced = true;
                let _ = tx.send(());
            }
        },
        &cancel,
        &kill,
    )
    .unwrap();
    let took = start.elapsed();
    drop(tx);
    actor.join().unwrap();
    (report, took)
}

#[test]
fn normal_run() {
    let r = run_plain(&build_spec("ok"));
    assert_eq!(r.result.outcome, Outcome::Success);
    assert_eq!(r.result.exit_code, 0);
    assert!(r.tracker.saw_done);
    assert_eq!(r.tracker.stages.len(), 5); // validate lift compile archive install
    assert_eq!(r.tracker.heartbeat, Some(30));
    assert!(r.result.message.starts_with("finished"));
    assert!(!r.cancelled);
}

#[test]
fn lines_arrive_on_the_callers_thread_in_order() {
    let mut spec = build_spec("stages");
    spec.env.push(("FO2_FAKE_STEP_MS".into(), "20".into()));
    let mut kinds = Vec::new();
    let me = std::thread::current().id();
    let r = run(
        &spec,
        &mut |l| {
            assert_eq!(std::thread::current().id(), me);
            kinds.push((l.kind, l.stage.clone()));
        },
        &CancelToken::new(),
        &CancelToken::new(),
    )
    .unwrap();
    assert_eq!(r.result.outcome, Outcome::Success);
    assert_eq!(kinds.first().unwrap().1, "validate");
    assert_eq!(kinds.last().unwrap(), &(Kind::Done, "done".to_string()));
}

#[test]
fn check_game_verdicts() {
    let mut spec = spec_with("ok", &["--game", "game dir", "--check-game"]);
    spec.check = true;
    let r = run_plain(&spec);
    assert_eq!(r.result.outcome, Outcome::Success);
    assert!(r.result.message.contains("2.1.0.9"));

    let mut spec = spec_with("fail", &["--game", "game dir", "--check-game"]);
    spec.check = true;
    let r = run_plain(&spec);
    assert_eq!(r.result.outcome, Outcome::Problem);
    assert_eq!(r.result.message, "FlatOut2.exe is not version 2.1.0.9"); // the builder's words, unchanged
}

#[test]
fn exit_codes_0_1_and_other() {
    let r = run_plain(&build_spec("fail"));
    assert_eq!(
        (r.result.outcome, r.result.exit_code),
        (Outcome::Problem, 1)
    );
    let r = run_plain(&build_spec("crash"));
    assert_eq!(
        (r.result.outcome, r.result.exit_code),
        (Outcome::Unexpected, 3)
    );
    assert!(r.result.message.contains("unexpectedly"));
}

#[test]
fn noisy_output_partial_line_and_crlf() {
    let r = run_plain(&build_spec("noisy"));
    assert_eq!(r.result.outcome, Outcome::Success);
    let log = &r.tracker.log;
    assert!(log.iter().any(|l| l == "some tool noise")); // garbage is kept
    assert!(log
        .iter()
        .any(|l| l == "[fo2build] lift banana not a percent"));
    assert!(r.tracker.saw_done); // the last line has no newline
    assert_eq!(r.tracker.percent, Some(100));
}

#[test]
fn silent_tool_neither_hangs_nor_invents_lines() {
    // no output at all, then a clean exit
    let spec = RunSpec::new(vec![
        python().into(),
        "-I".into(),
        "-c".into(),
        "import time; time.sleep(0.5)".into(),
    ]);
    let start = Instant::now();
    let r = run_plain(&spec);
    assert_eq!(r.result.outcome, Outcome::Success);
    assert!(r.tracker.log.is_empty());
    assert!(start.elapsed() < Duration::from_secs(10));
}

#[test]
fn silent_tool_cancel_is_bounded() {
    // a silent child, no stop file: Cancel must still end it (SIGTERM on Linux, kill on Windows)
    let mut spec = RunSpec::new(vec![
        python().into(),
        "-I".into(),
        "-c".into(),
        "import time; time.sleep(60)".into(),
    ]);
    spec.cancel_grace = Duration::from_millis(500);
    let cancel = CancelToken::new();
    let c2 = cancel.clone();
    let t = std::thread::spawn(move || {
        std::thread::sleep(Duration::from_millis(300));
        c2.cancel();
    });
    let start = Instant::now();
    let r = run(&spec, &mut |_| {}, &cancel, &CancelToken::new()).unwrap();
    t.join().unwrap();
    assert!(start.elapsed() < Duration::from_secs(10));
    assert!(r.cancelled);
    assert_ne!(r.result.outcome, Outcome::Success);
}

#[test]
fn cancel_without_stop_file() {
    let (r, _) = run_and_cancel(build_spec("slow"), |c, _| c.cancel());
    assert!(r.cancelled);
    if cfg!(windows) {
        // no soft stop without a stop file on Windows: ended for good
        assert_eq!(r.result.outcome, Outcome::Forced);
    } else {
        assert_eq!(r.result.outcome, Outcome::Interrupted);
        assert_eq!(r.result.exit_code, 130);
        assert_eq!(r.result.message, "interrupted; run again to resume");
    }
}

#[test]
fn cancel_writes_the_stop_file_and_only_that() {
    // `polite` ignores every signal: only the file ends it, with the builder's own words and exit code 130
    let work = scratch("arbeit ö ");
    let (spec, stop) = spec_with_stop("polite", work.path());
    assert!(stop.starts_with(work.path().join("state")));
    assert!(stop
        .file_name()
        .unwrap()
        .to_string_lossy()
        .starts_with("stop-"));
    assert!(!stop.exists()); // chosen, not yet created
    let (r, took) = run_and_cancel(spec, |c, _| c.cancel());
    assert_eq!(r.result.outcome, Outcome::Interrupted);
    assert_eq!(r.result.exit_code, 130);
    assert_eq!(r.result.message, "interrupted; run again to resume");
    assert!(took < Duration::from_secs(15));
    assert!(!stop.exists()); // the launcher removes its own file after the exit

    // each invocation gets a different name
    let again = new_stop_file(work.path()).unwrap();
    assert_ne!(again, stop);
}

#[test]
fn immediate_cancel_before_the_first_line() {
    let work = scratch("sofort");
    let (spec, _stop) = spec_with_stop("slow", work.path());
    let cancel = CancelToken::new();
    cancel.cancel(); // already set when the run starts
    let r = run(&spec, &mut |_| {}, &cancel, &CancelToken::new()).unwrap();
    assert_eq!(r.result.outcome, Outcome::Interrupted);
    assert_eq!(r.result.exit_code, 130);
}

#[test]
fn stop_file_exists_at_start() {
    // a request cannot be lost in a race: the builder stops at once with 130
    let work = scratch("early");
    let (spec, stop) = spec_with_stop("slow", work.path());
    std::fs::write(&stop, "stop\n").unwrap();
    let r = run_plain(&spec);
    assert_eq!(r.result.outcome, Outcome::Interrupted);
    assert_eq!(r.result.exit_code, 130);
}

#[test]
fn stubborn_builder_is_killed_after_the_grace_period() {
    let work = scratch("stur");
    let (mut spec, stop) = spec_with_stop("stubborn", work.path());
    spec.cancel_grace = Duration::from_millis(400);
    let (r, took) = run_and_cancel(spec, |c, _| c.cancel());
    assert_eq!(r.result.outcome, Outcome::Forced);
    assert_eq!(r.result.message, "Stopped without a clean exit");
    assert!(took < Duration::from_secs(15));
    assert!(!stop.exists());
}

#[test]
fn second_cancel_kills_at_once() {
    let work = scratch("zweimal");
    let (spec, _) = spec_with_stop("stubborn", work.path()); // grace period 20 s
    let (r, took) = run_and_cancel(spec, |c, k| {
        c.cancel();
        std::thread::sleep(Duration::from_millis(200));
        k.cancel();
    });
    assert_eq!(r.result.outcome, Outcome::Forced);
    assert!(took < Duration::from_secs(10), "took {took:?}");
}

#[test]
fn spawn_failure_is_an_error() {
    let spec = RunSpec::new(vec!["/nonexistent/definitely-not-a-program".into()]);
    let err = run(&spec, &mut |_| {}, &CancelToken::new(), &CancelToken::new()).unwrap_err();
    assert!(err.message.contains("cannot start"));
    assert!(run(
        &RunSpec::new(vec![]),
        &mut |_| {},
        &CancelToken::new(),
        &CancelToken::new()
    )
    .is_err());
}

#[test]
fn spaces_and_non_ascii_reach_the_child_as_single_arguments() {
    let dir = scratch("args ö ");
    let record = dir.path().join("args.txt");
    let game = "C:/Spiele mit Leerzeichen/Fl\u{f6}ut 2";
    let mut spec = spec_with(
        "ok",
        &[
            "--game", game, "--out", "out", "--work", "work", "--jobs", "3",
        ],
    );
    spec.env
        .push(("FO2_FAKE_ARGS".into(), record.clone().into()));
    let r = run_plain(&spec);
    assert_eq!(r.result.outcome, Outcome::Success);
    let text = std::fs::read_to_string(&record).unwrap();
    assert_eq!(
        text,
        format!("--game\n{game}\n--out\nout\n--work\nwork\n--jobs\n3\n")
    );
}

// ---- the process tree ----------------------------------------------------------------------------------------

#[cfg(unix)]
fn alive(pid: u32) -> bool {
    match std::fs::read_to_string(format!("/proc/{pid}/stat")) {
        Ok(stat) => {
            stat.rsplit(')')
                .next()
                .and_then(|r| r.trim().chars().next())
                != Some('Z')
        }
        Err(_) => false,
    }
}

#[cfg(windows)]
fn alive(pid: u32) -> bool {
    #[link(name = "kernel32")]
    extern "system" {
        fn OpenProcess(access: u32, inherit: i32, pid: u32) -> *mut std::ffi::c_void;
        fn WaitForSingleObject(handle: *mut std::ffi::c_void, ms: u32) -> u32;
        fn CloseHandle(handle: *mut std::ffi::c_void) -> i32;
    }
    // SAFETY: documented kernel32 calls; the handle is closed.
    unsafe {
        let handle = OpenProcess(0x0010_0000, 0, pid); // SYNCHRONIZE
        if handle.is_null() {
            return false;
        }
        let exited = WaitForSingleObject(handle, 0) == 0;
        CloseHandle(handle);
        !exited
    }
}

fn wait_dead(pid: u32) -> bool {
    for _ in 0..200 {
        if !alive(pid) {
            return true;
        }
        std::thread::sleep(Duration::from_millis(25));
    }
    false
}

fn grandchild_run(scenario: &str) -> (RunReport, u32) {
    let dir = scratch("enkel");
    let pid_file = dir.path().join("grandchild.pid");
    let work = dir.path().join("work");
    let (mut spec, _) = spec_with_stop(scenario, &work);
    spec.env
        .push(("FO2_FAKE_GRANDCHILD".into(), pid_file.clone().into()));
    spec.cancel_grace = Duration::from_millis(400);
    let (report, _) = run_and_cancel(spec, |c, _| c.cancel());
    let pid: u32 = std::fs::read_to_string(&pid_file)
        .unwrap()
        .trim()
        .parse()
        .unwrap();
    (report, pid)
}

#[cfg(unix)]
fn force_kill(pid: u32) {
    let _ = std::process::Command::new("kill")
        .arg("-9")
        .arg(pid.to_string())
        .status();
}
#[cfg(windows)]
fn force_kill(pid: u32) {
    let _ = std::process::Command::new("taskkill")
        .args(["/F", "/PID", &pid.to_string()])
        .status();
}

#[test]
fn forced_kill_takes_the_whole_tree() {
    // a grandchild in the builder's own group (Linux) or job (Windows) dies with it
    let (r, pid) = grandchild_run("tree");
    assert_eq!(r.result.outcome, Outcome::Forced);
    let dead = wait_dead(pid);
    if !dead {
        force_kill(pid);
    }
    assert!(
        dead,
        "the grandchild {pid} survived a forced kill of the tree"
    );
}

#[test]
fn detached_grandchild_documented_limit() {
    let (r, pid) = grandchild_run("orphan");
    assert_eq!(r.result.outcome, Outcome::Forced);
    if cfg!(windows) {
        // the Job Object holds every descendant, detached or not
        let dead = wait_dead(pid);
        if !dead {
            force_kill(pid);
        }
        assert!(dead, "a detached grandchild escaped the Job Object");
    } else {
        // Linux: a tool in its own session is outside the group; this is the limit docs/launcher.md states
        // (the cooperative stop file is the real path). Asserted so that a change of behaviour is noticed.
        let survived = alive(pid);
        force_kill(pid);
        assert!(
            survived,
            "the detached grandchild died: update the documented Linux limit"
        );
    }
}

// ---- the BuildRunner trait over a fake kit -------------------------------------------------------------------

fn fake_kit(root: &Path) -> KitHandle {
    let dir = root.join("tools").join("release");
    std::fs::create_dir_all(&dir).unwrap();
    std::fs::copy(fake(), dir.join("fo2build.py")).unwrap();
    KitHandle {
        id: KitId {
            git_commit: "0".repeat(40),
            platform: "test".into(),
        },
        root: root.to_path_buf(),
    }
}

#[test]
fn process_build_runner_check_and_build() {
    let dir = scratch("kit ö ");
    let kit = fake_kit(&dir.path().join("kit"));
    let runner = ProcessBuildRunner {
        interpreter: Some(python()),
        ..Default::default()
    };
    // the scenario comes from the launcher's own environment here; set it once for this process's test
    std::env::set_var("FO2_FAKE_SCENARIO", "ok");
    let cancel = CancelToken::new();
    let check = runner
        .check_game(&kit, &dir.path().join("game"), &cancel)
        .unwrap();
    assert_eq!(check.outcome, Outcome::Success);
    assert!(check.message.contains("2.1.0.9"));

    let paths = BuildPaths {
        game: dir.path().join("game"),
        work: dir.path().join("work"),
        out: dir.path().join("out"),
    };
    let mut stages = Vec::new();
    let result = runner
        .build(&kit, &paths, &mut |p| stages.push(p.stage.clone()), &cancel)
        .unwrap();
    assert_eq!(result.outcome, Outcome::Success);
    assert_eq!(stages.first().map(String::as_str), Some("validate"));
    assert_eq!(stages.last().map(String::as_str), Some("done"));
    assert!(std::fs::read_dir(paths.work.join("state"))
        .unwrap()
        .next()
        .is_none()); // stop file removed

    let bad = KitHandle {
        root: dir.path().join("no such kit"),
        ..kit
    };
    // the interpreter starts but the script does not exist: python exits with 2
    let result = runner.check_game(&bad, &paths.game, &cancel).unwrap();
    assert_eq!(result.outcome, Outcome::Unexpected);
    let broken = ProcessBuildRunner {
        interpreter: Some(dir.path().join("no python")),
        ..Default::default()
    };
    let err = broken.check_game(&bad, &paths.game, &cancel).unwrap_err();
    assert_eq!(err.kind, ErrorKind::Other);
}
