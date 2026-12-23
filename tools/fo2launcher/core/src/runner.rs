//! Starts the builder: stop file, reader thread, tree kill. Owner: L1b (port of `launcher/src/runner.cpp`).
//!
//! The protocol (INTERFACES.md "Stop protocol"):
//!
//! * stdout is a pipe that a reader thread drains at all times; the parsed lines reach the caller's callback on the
//!   caller's thread. stderr goes to a log file (or nowhere).
//! * Cancel writes the run's unique stop file and waits `cancel_grace` (20 s) for the builder to stop on its own
//!   (exit code 130). Then the whole process tree is killed. The launcher never deletes the stop file while the
//!   builder is running, and removes it afterwards. A run without a stop file (`--check-game`) is asked with SIGTERM
//!   on Linux and killed at once on Windows.
//! * Windows: the builder is created suspended, assigned to a Job Object with kill-on-close, and only then
//!   resumed, so no descendant can escape the job. Closing the job (also when the launcher dies) kills all of it.
//! * Linux: the builder leads its own process group and a forced kill sends SIGKILL to the group. **Limit:**
//!   `fo2build.py` starts its tools in new sessions (`fo2build.py:338`); those are not in the group and survive a
//!   forced kill. The cooperative stop file is the real path (the builder cleans its tools up itself).
//! * Every wait is bounded: after the builder exited, the reader gets `DRAIN` to finish (a detached grandchild may
//!   hold the pipe open); the reader thread is then left to end by itself.
//!
//! Only `std` plus raw declarations of a few kernel32 / libc functions; no extra crates.

use std::ffi::OsString;
use std::io::Read;
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::sync::mpsc::{self, RecvTimeoutError};
use std::time::{Duration, Instant};

use crate::flow::{
    BuildPaths, BuildProgress, BuildRunner, CancelToken, ErrorKind, FlowError, KitHandle, RunResult,
};
use crate::progress::{Kind, Line, LineParser, Tracker};

/// The grace period between the stop file and the kill.
pub const CANCEL_GRACE: Duration = Duration::from_secs(20);
/// How long the reader may take to deliver the last lines after the builder has exited.
const DRAIN: Duration = Duration::from_millis(1500);
const POLL: Duration = Duration::from_millis(10);

/// One child to run.
#[derive(Clone, Debug)]
pub struct RunSpec {
    /// `argv[0]` is the program; never a shell string.
    pub argv: Vec<OsString>,
    /// Added to the launcher's environment (tests use it for the fake builder's scenario).
    pub env: Vec<(OsString, OsString)>,
    /// The `--stop-file` of this run: Cancel writes it. `None`: Cancel uses SIGTERM (Windows: kills).
    pub stop_file: Option<PathBuf>,
    /// Appended to; `None` discards stderr.
    pub stderr_log: Option<PathBuf>,
    pub cancel_grace: Duration,
    /// A `--check-game` run (its success message is the last `validate` line).
    pub check: bool,
}

impl RunSpec {
    pub fn new(argv: Vec<OsString>) -> Self {
        RunSpec {
            argv,
            env: Vec::new(),
            stop_file: None,
            stderr_log: None,
            cancel_grace: CANCEL_GRACE,
            check: false,
        }
    }
}

/// Everything a finished run leaves behind.
#[derive(Clone, Debug)]
pub struct RunReport {
    pub result: RunResult,
    pub tracker: Tracker,
    /// A cancel was requested while the run was active.
    pub cancelled: bool,
}

// ---------------------------------------------------------------------------------------------------------------
// The process tree
// ---------------------------------------------------------------------------------------------------------------

#[cfg(unix)]
mod tree {
    use super::*;
    use std::os::unix::process::CommandExt;

    extern "C" {
        fn kill(pid: i32, sig: i32) -> i32;
    }
    const SIGTERM: i32 = 15;
    const SIGKILL: i32 = 9;

    pub struct Tree {
        pgid: i32,
    }

    pub fn prepare(command: &mut Command) {
        command.process_group(0); // the builder leads a new group
    }

    pub fn adopt(child: &Child) -> Result<Tree, String> {
        Ok(Tree {
            pgid: child.id() as i32,
        })
    }

    impl Tree {
        /// The soft stop without a stop file.
        pub fn terminate(&self, child: &Child) {
            // SAFETY: plain kill(2) on a pid we own and have not reaped yet.
            unsafe { kill(child.id() as i32, SIGTERM) };
        }
        /// Forced: SIGKILL to the whole group.
        pub fn kill(&self, child: &mut Child) {
            // SAFETY: the group id is the pid of our unreaped child, so it cannot name an unrelated group.
            unsafe { kill(-self.pgid, SIGKILL) };
            let _ = child.kill();
        }
        pub fn resume(&self, _child: &Child) -> Result<(), String> {
            Ok(())
        }
        /// Windows kills at once without a stop file; here SIGTERM is enough.
        pub const SOFT_STOP: bool = true;
    }
}

#[cfg(windows)]
mod tree {
    use super::*;
    use std::ffi::c_void;
    use std::os::windows::io::AsRawHandle;
    use std::os::windows::process::CommandExt;

    type Handle = *mut c_void;

    #[repr(C)]
    struct BasicLimit {
        per_process_user_time_limit: i64,
        per_job_user_time_limit: i64,
        limit_flags: u32,
        minimum_working_set_size: usize,
        maximum_working_set_size: usize,
        active_process_limit: u32,
        affinity: usize,
        priority_class: u32,
        scheduling_class: u32,
    }
    #[repr(C)]
    struct IoCounters {
        counts: [u64; 6],
    }
    #[repr(C)]
    struct ExtendedLimit {
        basic: BasicLimit,
        io: IoCounters,
        process_memory_limit: usize,
        job_memory_limit: usize,
        peak_process_memory_used: usize,
        peak_job_memory_used: usize,
    }
    #[repr(C)]
    struct ThreadEntry {
        size: u32,
        usage: u32,
        thread_id: u32,
        owner_process_id: u32,
        base_priority: i32,
        delta_priority: i32,
        flags: u32,
    }

    #[link(name = "kernel32")]
    extern "system" {
        fn CreateJobObjectW(attributes: *mut c_void, name: *const u16) -> Handle;
        fn SetInformationJobObject(job: Handle, class: i32, info: *mut c_void, len: u32) -> i32;
        fn AssignProcessToJobObject(job: Handle, process: Handle) -> i32;
        fn TerminateJobObject(job: Handle, exit_code: u32) -> i32;
        fn CloseHandle(handle: Handle) -> i32;
        fn CreateToolhelp32Snapshot(flags: u32, pid: u32) -> Handle;
        fn Thread32First(snapshot: Handle, entry: *mut ThreadEntry) -> i32;
        fn Thread32Next(snapshot: Handle, entry: *mut ThreadEntry) -> i32;
        fn OpenThread(access: u32, inherit: i32, thread_id: u32) -> Handle;
        fn ResumeThread(thread: Handle) -> u32;
    }

    const CREATE_SUSPENDED: u32 = 0x0000_0004;
    const CREATE_NO_WINDOW: u32 = 0x0800_0000;
    const JOB_OBJECT_EXTENDED_LIMIT_INFORMATION: i32 = 9;
    const JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE: u32 = 0x2000;
    const TH32CS_SNAPTHREAD: u32 = 4;
    const THREAD_SUSPEND_RESUME: u32 = 2;

    pub struct Tree {
        job: Handle,
    }

    // The handle is only used through the kernel's thread-safe calls.
    unsafe impl Send for Tree {}

    pub fn prepare(command: &mut Command) {
        command.creation_flags(CREATE_SUSPENDED | CREATE_NO_WINDOW);
    }

    /// Create the job, put the (still suspended) child into it.
    pub fn adopt(child: &Child) -> Result<Tree, String> {
        // SAFETY: documented kernel32 calls with valid arguments; the handle is closed in `Drop`.
        unsafe {
            let job = CreateJobObjectW(std::ptr::null_mut(), std::ptr::null());
            if job.is_null() {
                return Err(format!(
                    "CreateJobObject failed: {}",
                    std::io::Error::last_os_error()
                ));
            }
            let mut info: ExtendedLimit = std::mem::zeroed();
            info.basic.limit_flags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            let ok = SetInformationJobObject(
                job,
                JOB_OBJECT_EXTENDED_LIMIT_INFORMATION,
                (&mut info as *mut ExtendedLimit).cast(),
                std::mem::size_of::<ExtendedLimit>() as u32,
            );
            if ok == 0 || AssignProcessToJobObject(job, child.as_raw_handle().cast()) == 0 {
                let error = std::io::Error::last_os_error();
                CloseHandle(job);
                return Err(format!("cannot put the builder into a job object: {error}"));
            }
            Ok(Tree { job })
        }
    }

    impl Tree {
        pub fn terminate(&self, _child: &Child) {
            // no soft stop without a stop file on Windows (see SOFT_STOP)
        }
        pub fn kill(&self, child: &mut Child) {
            // SAFETY: the job handle is valid until `Drop`.
            unsafe { TerminateJobObject(self.job, 1) };
            let _ = child.kill();
        }
        /// Resume the suspended main thread of the child (the job already holds the process).
        pub fn resume(&self, child: &Child) -> Result<(), String> {
            let pid = child.id();
            // SAFETY: toolhelp snapshot iteration with correctly sized entries; every handle is closed.
            unsafe {
                let snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
                if snapshot as isize == -1 {
                    return Err(format!(
                        "cannot list threads: {}",
                        std::io::Error::last_os_error()
                    ));
                }
                let mut entry: ThreadEntry = std::mem::zeroed();
                entry.size = std::mem::size_of::<ThreadEntry>() as u32;
                let mut resumed = false;
                let mut more = Thread32First(snapshot, &mut entry) != 0;
                while more {
                    if entry.owner_process_id == pid {
                        let thread = OpenThread(THREAD_SUSPEND_RESUME, 0, entry.thread_id);
                        if !thread.is_null() {
                            if ResumeThread(thread) != u32::MAX {
                                resumed = true;
                            }
                            CloseHandle(thread);
                        }
                    }
                    entry.size = std::mem::size_of::<ThreadEntry>() as u32;
                    more = Thread32Next(snapshot, &mut entry) != 0;
                }
                CloseHandle(snapshot);
                if resumed {
                    Ok(())
                } else {
                    Err("cannot resume the builder's main thread".to_string())
                }
            }
        }
        /// Windows has no verified soft stop for console children: no stop file means kill.
        pub const SOFT_STOP: bool = false;
    }

    impl Drop for Tree {
        fn drop(&mut self) {
            // Kill-on-close: whatever is left of the job dies with the handle.
            // SAFETY: closing our own handle once.
            unsafe { CloseHandle(self.job) };
        }
    }
}

/// A started child that is killed (with its tree) if the run is abandoned.
struct Running {
    child: Child,
    tree: tree::Tree,
    reaped: bool,
}

impl Drop for Running {
    fn drop(&mut self) {
        if !self.reaped {
            self.tree.kill(&mut self.child);
            let _ = self.child.wait();
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The run
// ---------------------------------------------------------------------------------------------------------------

fn write_stop_file(path: &Path) -> bool {
    use std::io::Write;
    std::fs::OpenOptions::new()
        .write(true)
        .create(true)
        .truncate(true)
        .open(path)
        .and_then(|mut f| f.write_all(b"stop\n"))
        .is_ok()
}

fn exit_code_of(status: std::process::ExitStatus) -> i32 {
    #[cfg(unix)]
    {
        use std::os::unix::process::ExitStatusExt;
        if let Some(signal) = status.signal() {
            return -signal;
        }
    }
    status.code().unwrap_or(-1)
}

/// Run one child to its end. `on_line` sees every parsed line on this thread. `cancel` asks for a cooperative stop
/// (a second look at the token is not needed: the first request starts the grace period); `kill` ends the run at
/// once (the UI's second Cancel click). Errors only when the child cannot be started.
pub fn run(
    spec: &RunSpec,
    on_line: &mut dyn FnMut(&Line),
    cancel: &CancelToken,
    kill: &CancelToken,
) -> Result<RunReport, FlowError> {
    let Some(program) = spec.argv.first() else {
        return Err(FlowError::new(ErrorKind::Other, "no program to run"));
    };
    let start_error = |e: String| {
        FlowError::new(
            ErrorKind::Other,
            format!("cannot start {}: {e}", program.to_string_lossy()),
        )
    };

    let mut command = Command::new(program);
    command
        .args(&spec.argv[1..])
        .stdin(Stdio::null())
        .stdout(Stdio::piped());
    for (key, value) in &spec.env {
        command.env(key, value);
    }
    let log = spec.stderr_log.as_ref().and_then(|p| {
        std::fs::OpenOptions::new()
            .append(true)
            .create(true)
            .open(p)
            .ok()
    });
    command.stderr(match log {
        Some(file) => Stdio::from(file),
        None => Stdio::null(),
    });
    tree::prepare(&mut command);
    let mut child = command.spawn().map_err(|e| start_error(e.to_string()))?;
    let stdout = child.stdout.take();
    let tree = match tree::adopt(&child) {
        Ok(t) => t,
        Err(e) => {
            let _ = child.kill();
            let _ = child.wait();
            return Err(start_error(e));
        }
    };
    let mut running = Running {
        child,
        tree,
        reaped: false,
    };
    if let Err(e) = running.tree.resume(&running.child) {
        return Err(start_error(e)); // `Running::drop` kills it
    }

    // The reader drains the pipe at all times, so a full pipe never stalls the builder.
    let (tx, rx) = mpsc::channel::<Line>();
    let reader = std::thread::spawn(move || {
        let mut parser = LineParser::new(|line| {
            let _ = tx.send(line);
        });
        if let Some(mut out) = stdout {
            let mut buffer = [0u8; 4096];
            loop {
                match out.read(&mut buffer) {
                    Ok(0) => break,
                    Ok(n) => parser.feed(&buffer[..n]),
                    Err(e) if e.kind() == std::io::ErrorKind::Interrupted => {}
                    Err(_) => break,
                }
            }
        }
        parser.finish();
    });

    let mut tracker = Tracker::new();
    let mut deliver = |line: Line, tracker: &mut Tracker| {
        tracker.apply(&line);
        on_line(&line);
    };
    let mut reader_done = false;
    let mut cancelled = false;
    let mut cancel_at = Instant::now();
    let mut forced = false;
    let exit_status;
    loop {
        if reader_done {
            std::thread::sleep(POLL);
        } else {
            match rx.recv_timeout(POLL) {
                Ok(line) => deliver(line, &mut tracker),
                Err(RecvTimeoutError::Timeout) => {}
                Err(RecvTimeoutError::Disconnected) => reader_done = true,
            }
        }
        if !forced && kill.is_cancelled() {
            forced = true;
            running.tree.kill(&mut running.child);
        }
        if !cancelled && (cancel.is_cancelled() || kill.is_cancelled()) {
            cancelled = true;
            cancel_at = Instant::now();
            let asked = spec.stop_file.as_deref().is_some_and(write_stop_file);
            if !asked && !forced {
                if tree::Tree::SOFT_STOP {
                    running.tree.terminate(&running.child);
                } else {
                    forced = true;
                    running.tree.kill(&mut running.child);
                }
            }
        }
        if cancelled && !forced && cancel_at.elapsed() > spec.cancel_grace {
            forced = true;
            running.tree.kill(&mut running.child);
        }
        match running.child.try_wait() {
            Ok(Some(status)) => {
                exit_status = Some(status);
                break;
            }
            Ok(None) => {}
            Err(_) => {
                exit_status = None;
                break;
            }
        }
    }
    running.reaped = true;

    // Bounded drain: a grandchild that holds the pipe open must not hold us up.
    let deadline = Instant::now() + DRAIN;
    while !reader_done {
        let left = deadline.saturating_duration_since(Instant::now());
        match rx.recv_timeout(left.max(Duration::from_millis(1))) {
            Ok(line) => deliver(line, &mut tracker),
            Err(RecvTimeoutError::Timeout) => break,
            Err(RecvTimeoutError::Disconnected) => reader_done = true,
        }
        if Instant::now() >= deadline {
            break;
        }
    }
    if reader_done {
        let _ = reader.join();
    } // else: the thread ends when the last holder of the pipe goes away
    drop(running); // closes the job (kill-on-close) on Windows

    if let Some(stop) = &spec.stop_file {
        let _ = std::fs::remove_file(stop); // ours; the builder never deletes it
    }
    let code = exit_status.map_or(-1, exit_code_of);
    let result = tracker.finish(code, forced, cancelled, spec.check);
    Ok(RunReport {
        result,
        tracker,
        cancelled,
    })
}

// ---------------------------------------------------------------------------------------------------------------
// The real BuildRunner
// ---------------------------------------------------------------------------------------------------------------

/// `<work>/state/stop-<pid>-<unix time>`, unique per invocation and checked not to exist. The folder is created.
pub fn new_stop_file(work: &Path) -> Result<PathBuf, FlowError> {
    let dir = work.join("state");
    if std::fs::create_dir_all(&dir).is_err() || !dir.is_dir() {
        return Err(FlowError::new(
            ErrorKind::Other,
            format!(
                "Cannot create the folder {} for the stop file.",
                dir.display()
            ),
        ));
    }
    let pid = std::process::id();
    static COUNTER: std::sync::atomic::AtomicU64 = std::sync::atomic::AtomicU64::new(0);
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_or(0, |d| d.as_secs());
    for _ in 0..100u64 {
        // the counter keeps names of one process distinct even within a second
        let stamp = now + COUNTER.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
        let path = dir.join(format!("stop-{pid}-{stamp}"));
        if std::fs::symlink_metadata(&path).is_err() {
            return Ok(path);
        }
    }
    Err(FlowError::new(
        ErrorKind::Other,
        format!(
            "Cannot find a free name for the stop file in {}.",
            dir.display()
        ),
    ))
}

/// The interpreter the builder runs under: the kit's own Python on Windows, `python3` on Linux.
pub fn default_interpreter(kit: &KitHandle) -> PathBuf {
    if cfg!(windows) {
        kit.root.join("tools").join("python").join("python.exe")
    } else {
        PathBuf::from("python3")
    }
}

/// `<python> -I <builder> <args...>`; never a shell string.
pub fn builder_argv(interpreter: &Path, builder: &Path, args: &[OsString]) -> Vec<OsString> {
    let mut argv = vec![
        interpreter.as_os_str().to_owned(),
        OsString::from("-I"),
        builder.as_os_str().to_owned(),
    ];
    argv.extend(args.iter().cloned());
    argv
}

/// The builder as a child process of the launcher.
#[derive(Clone, Debug)]
pub struct ProcessBuildRunner {
    /// The interpreter `--self-check` verified; `None`: `default_interpreter`.
    pub interpreter: Option<PathBuf>,
    pub stderr_log: Option<PathBuf>,
    pub jobs: Option<u32>,
    pub cancel_grace: Duration,
    /// Set by the UI's second Cancel click: ends the run at once.
    pub kill: CancelToken,
}

impl Default for ProcessBuildRunner {
    fn default() -> Self {
        ProcessBuildRunner {
            interpreter: None,
            stderr_log: None,
            jobs: None,
            cancel_grace: CANCEL_GRACE,
            kill: CancelToken::new(),
        }
    }
}

fn to_progress(line: &Line) -> Option<BuildProgress> {
    match line.kind {
        Kind::Other => None,
        _ => Some(BuildProgress {
            stage: line.stage.clone(),
            percent: line.percent,
            message: line.message.clone(),
            heartbeat_seconds: line.heartbeat_seconds,
        }),
    }
}

impl ProcessBuildRunner {
    fn interpreter_for(&self, kit: &KitHandle) -> PathBuf {
        self.interpreter
            .clone()
            .unwrap_or_else(|| default_interpreter(kit))
    }

    fn spec(
        &self,
        kit: &KitHandle,
        args: Vec<OsString>,
        stop_file: Option<PathBuf>,
        check: bool,
    ) -> RunSpec {
        let mut spec = RunSpec::new(builder_argv(
            &self.interpreter_for(kit),
            &kit.builder_script(),
            &args,
        ));
        spec.stop_file = stop_file;
        spec.stderr_log = self.stderr_log.clone();
        spec.cancel_grace = self.cancel_grace;
        spec.check = check;
        spec
    }
}

impl BuildRunner for ProcessBuildRunner {
    fn check_game(
        &self,
        kit: &KitHandle,
        game: &Path,
        cancel: &CancelToken,
    ) -> Result<RunResult, FlowError> {
        let args = vec![
            OsString::from("--game"),
            game.as_os_str().to_owned(),
            OsString::from("--check-game"),
        ];
        let spec = self.spec(kit, args, None, true);
        // A game check is short and writes nothing: no stop file.
        Ok(run(&spec, &mut |_| {}, cancel, &self.kill)?.result)
    }

    fn build(
        &self,
        kit: &KitHandle,
        paths: &BuildPaths,
        on_progress: &mut dyn FnMut(&BuildProgress),
        cancel: &CancelToken,
    ) -> Result<RunResult, FlowError> {
        let stop = new_stop_file(&paths.work)?;
        let mut args: Vec<OsString> = vec![
            "--game".into(),
            paths.game.as_os_str().to_owned(),
            "--out".into(),
            paths.out.as_os_str().to_owned(),
            "--work".into(),
            paths.work.as_os_str().to_owned(),
        ];
        if let Some(jobs) = self.jobs.filter(|j| *j > 0) {
            args.push("--jobs".into());
            args.push(jobs.to_string().into());
        }
        args.push("--stop-file".into());
        args.push(stop.as_os_str().to_owned());
        let spec = self.spec(kit, args, Some(stop), false);
        let report = run(
            &spec,
            &mut |line| {
                if let Some(p) = to_progress(line) {
                    on_progress(&p);
                }
            },
            cancel,
            &self.kill,
        )?;
        Ok(report.result)
    }
}
