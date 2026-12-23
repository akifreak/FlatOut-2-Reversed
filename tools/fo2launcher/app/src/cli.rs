use std::cell::Cell;
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use std::process::ExitCode;

use fo2launcher_core::detect::{check_prerequisites, RealSystem};
use fo2launcher_core::download::KitDownloader;
use fo2launcher_core::feed::GitHubFeed;
use fo2launcher_core::flow::{
    headless_install, parse_headless_args, BuildPaths, BuildProgress, BuildRunner, CancelToken,
    ErrorKind, Flow, FlowConfig, FlowError, FlowState, KitHandle, Outcome, RunResult, Step,
};
use fo2launcher_core::kits::DiskKitStore;
use fo2launcher_core::paths::{self, Dirs, Settings};
use fo2launcher_core::runner::ProcessBuildRunner;
use fo2launcher_core::verify::{ArchiveKitVerifier, KitPlatform};

pub(crate) fn settings(dirs: &Dirs) -> Settings {
    let mut settings = paths::default_settings(dirs, "");
    paths::load_settings(dirs, &mut settings);
    settings
}

pub(crate) fn prerequisites(settings: &Settings) -> Result<(), String> {
    let missing = check_prerequisites(&settings.interpreter, cfg!(windows), &RealSystem);
    if missing.is_empty() {
        Ok(())
    } else {
        Err(missing.join("\n"))
    }
}

pub fn self_check() -> Result<(), String> {
    let dirs = Dirs::system();
    let settings = settings(&dirs);
    println!("Config: {}", dirs.config);
    println!("Data: {}", dirs.data);
    println!("Downloads: {}", dirs.downloads_dir());
    println!("Work: {}", settings.work);
    println!("Install: {}", settings.out);
    prerequisites(&settings)?;
    println!("Prerequisites: OK");
    Ok(())
}

pub fn install(args: &[String]) -> Result<ExitCode, String> {
    let args = parse_headless_args(args)?;
    let request = args.request();
    let override_dirs = args.data_dir.is_some();
    let dirs = match args.data_dir {
        Some(root) => {
            let root = std::path::absolute(root).map_err(|error| error.to_string())?;
            Dirs::under_root(&paths::to_utf8(&root))
        }
        None => Dirs::system(),
    };
    let mut settings = settings(&dirs);
    if override_dirs {
        settings.work = dirs.work_dir();
        settings.out = dirs.install_dir();
    }
    for path in [
        &settings.work,
        &settings.out,
        &dirs.data,
        &dirs.cache,
        &dirs.config,
    ] {
        if paths::paths_overlap(&paths::to_utf8(&args.game), path) {
            return Err(format!("The game folder overlaps launcher path {path}."));
        }
    }
    prerequisites(&settings)?;
    std::fs::create_dir_all(&dirs.config)
        .map_err(|error| format!("Create config directory {}: {error}", dirs.config))?;
    let disk = DiskKitStore::open(Path::new(&dirs.data), Path::new(&dirs.downloads_dir()))
        .map_err(|error| error.to_string())?;
    let config = FlowConfig {
        request,
        platform: KitPlatform::running().name().into(),
        game: args.game,
        work: PathBuf::from(settings.work),
        out: PathBuf::from(settings.out),
    };
    let runner = InstallRunner {
        runner: ProcessBuildRunner {
            interpreter: (!cfg!(windows)).then(|| PathBuf::from(settings.interpreter)),
            stderr_log: Some(Path::new(&dirs.config).join("builder.log")),
            jobs: (settings.jobs > 0).then_some(settings.jobs),
            ..Default::default()
        },
        rejected_game: Cell::new(false),
    };
    let flow = Flow {
        feed: &GitHubFeed::default(),
        downloader: &KitDownloader::default(),
        verifier: &ArchiveKitVerifier,
        store: &disk,
        runner: &runner,
    };
    let mut stdout = io::stdout().lock();
    let result = headless_install(&flow, &config, &CancelToken::new(), &mut stdout);
    // Finalize the activation while still holding the store lock. Core keeps a
    // valid kit when the builder rejects the chosen game folder.
    let state = match (result, runner.rejected_game.get()) {
        (0, _) => FlowState::Ready {
            exe: fo2launcher_core::play::game_exe_path(&config.out),
        },
        (_, true) => FlowState::Failed {
            step: Step::CheckGame,
            kind: ErrorKind::Game,
            message: String::new(),
        },
        _ => FlowState::Failed {
            step: Step::Build,
            kind: ErrorKind::Build,
            message: String::new(),
        },
    };
    if let Err(error) = disk.finish(&state) {
        let _ = writeln!(stdout, "[launcher] failed at activate: {error}");
        return Ok(ExitCode::FAILURE);
    }
    Ok(if result == 0 {
        ExitCode::SUCCESS
    } else {
        ExitCode::FAILURE
    })
}

struct InstallRunner {
    runner: ProcessBuildRunner,
    rejected_game: Cell<bool>,
}

impl BuildRunner for InstallRunner {
    fn check_game(
        &self,
        kit: &KitHandle,
        game: &Path,
        cancel: &CancelToken,
    ) -> Result<RunResult, FlowError> {
        let verdict = self.runner.check_game(kit, game, cancel)?;
        self.rejected_game.set(verdict.outcome == Outcome::Problem);
        Ok(verdict)
    }

    fn build(
        &self,
        kit: &KitHandle,
        paths: &BuildPaths,
        progress: &mut dyn FnMut(&BuildProgress),
        cancel: &CancelToken,
    ) -> Result<RunResult, FlowError> {
        self.runner.build(kit, paths, progress, cancel)
    }
}
