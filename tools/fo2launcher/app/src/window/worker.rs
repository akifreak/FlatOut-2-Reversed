use std::fs::File;
use std::io::Read;
use std::path::{Path, PathBuf};
use std::sync::mpsc::SyncSender;

use fo2launcher_core::detect::{self, Candidate};
use fo2launcher_core::feed::GitHubFeed;
use fo2launcher_core::flow::{
    CancelToken, ErrorKind, Event, FlowConfig, FlowError, FlowState, ReleaseRequest, Step,
};
use fo2launcher_core::kits::{run_kit_flow, DiskKitStore};
use fo2launcher_core::paths::{self, Dirs, Settings};
use fo2launcher_core::play;
use fo2launcher_core::runner::ProcessBuildRunner;
use fo2launcher_core::space::{self, PROVISIONAL_INSTALL_BYTES, PROVISIONAL_WORK_BYTES};
use fo2launcher_core::verify::KitPlatform;

pub struct LocalState {
    pub dirs: Dirs,
    pub settings: Settings,
    pub candidates: Vec<Candidate>,
    pub active: Option<String>,
    pub playable: Option<PathBuf>,
}

pub fn discover() -> LocalState {
    let dirs = Dirs::system();
    let settings = crate::cli::settings(&dirs);
    let registry = detect::make_system_registry();
    let candidates = detect::detect_games(&detect::system_detect_env(Some(&*registry)));
    let active = active_kit(&dirs);
    let out = Path::new(&settings.out);
    let playable = (out.join("fo2build-install.json").is_file()
        && play::game_exe_path(out).is_file())
    .then(|| play::game_exe_path(out));
    LocalState {
        dirs,
        settings,
        candidates,
        active,
        playable,
    }
}

// Display-only: DiskKitStore owns the pointer and independently validates it
// before any builder can run. Never use a UI snapshot to select a builder.
fn active_kit(dirs: &Dirs) -> Option<String> {
    let kits = PathBuf::from(dirs.kits_dir());
    let pointer = kits.join("active");
    if !pointer.symlink_metadata().ok()?.is_file() {
        return None;
    }
    let mut name = String::new();
    File::open(pointer)
        .ok()?
        .take(128)
        .read_to_string(&mut name)
        .ok()?;
    let name = name.strip_suffix('\n').unwrap_or(&name);
    let (commit, platform) = name.split_at_checked(40)?;
    if platform != format!("-{}", KitPlatform::running().name())
        || !commit
            .bytes()
            .all(|c| c.is_ascii_digit() || (b'a'..=b'f').contains(&c))
        || !kits.join(name).is_dir()
    {
        return None;
    }
    Some(name.into())
}

pub fn save(dirs: &Dirs, settings: &Settings) -> Result<(), String> {
    for (label, path) in [("work", &settings.work), ("install", &settings.out)] {
        if !Path::new(path).is_absolute() || path.contains(['\n', '\r', '\0']) {
            return Err(format!("Enter a complete path for the {label} folder."));
        }
        for reserved in [&dirs.kits_dir(), &dirs.downloads_dir(), &dirs.config] {
            if paths::paths_overlap(path, reserved) {
                return Err(format!(
                    "The {label} folder overlaps launcher path {reserved}."
                ));
            }
        }
    }
    if paths::paths_overlap(&settings.work, &settings.out) {
        return Err("The work and install folders must not overlap.".into());
    }
    if !settings.game.is_empty() {
        if !Path::new(&settings.game).is_absolute() || settings.game.contains(['\n', '\r', '\0']) {
            return Err("Enter a complete path for the game folder.".into());
        }
        for path in [
            &settings.work,
            &settings.out,
            &dirs.data,
            &dirs.cache,
            &dirs.config,
        ] {
            if paths::paths_overlap(&settings.game, path) {
                return Err(format!("The game folder overlaps launcher path {path}."));
            }
        }
    }
    if !paths::save_settings(dirs, settings) {
        return Err(format!(
            "Could not save the launcher settings in {}.",
            dirs.config
        ));
    }
    Ok(())
}

pub enum Update {
    Progress(Event),
    Done {
        state: FlowState,
        active: Option<String>,
    },
}

pub struct Install {
    pub dirs: Dirs,
    pub settings: Settings,
    pub request: ReleaseRequest,
    pub cancel: CancelToken,
    pub kill: CancelToken,
}

impl Install {
    pub fn run(self, feed: &GitHubFeed, sender: SyncSender<Update>) {
        let state = match self.run_flow(feed, &sender) {
            Ok(state) => state,
            Err(_) if self.cancel.is_cancelled() => FlowState::Cancelled {
                step: Step::Resolve,
            },
            Err(error) => FlowState::Failed {
                step: Step::Resolve,
                kind: error.kind,
                message: error.message,
            },
        };
        let active = active_kit(&self.dirs);
        let _ = sender.send(Update::Done { state, active });
    }

    fn run_flow(
        &self,
        feed: &GitHubFeed,
        sender: &SyncSender<Update>,
    ) -> Result<FlowState, FlowError> {
        let setup_error = |message| FlowError::new(ErrorKind::Other, message);
        if self.settings.game.is_empty() {
            return Err(setup_error("Choose your FlatOut 2 folder first.".into()));
        }
        save(&self.dirs, &self.settings).map_err(setup_error)?;
        crate::cli::prerequisites(&self.settings).map_err(setup_error)?;
        let space = space::check_free_space(
            &self.settings.work,
            &self.settings.out,
            PROVISIONAL_WORK_BYTES,
            PROVISIONAL_INSTALL_BYTES,
            space::system_space_probe(),
        );
        if !space.ok {
            return Err(setup_error(space.message));
        }
        let disk = DiskKitStore::open(
            Path::new(&self.dirs.data),
            Path::new(&self.dirs.downloads_dir()),
        )?;
        let config = FlowConfig {
            request: self.request.clone(),
            platform: KitPlatform::running().name().into(),
            game: PathBuf::from(&self.settings.game),
            work: PathBuf::from(&self.settings.work),
            out: PathBuf::from(&self.settings.out),
        };
        let runner = ProcessBuildRunner {
            interpreter: (!cfg!(windows)).then(|| PathBuf::from(&self.settings.interpreter)),
            stderr_log: Some(Path::new(&self.dirs.config).join("builder.log")),
            jobs: (self.settings.jobs > 0).then_some(self.settings.jobs),
            kill: self.kill.clone(),
            ..Default::default()
        };
        let flow_state = run_kit_flow(
            feed,
            &disk,
            &runner,
            &config,
            &mut |event| {
                if !matches!(event, Event::Finished(_))
                    && sender.send(Update::Progress(event.clone())).is_err()
                {
                    self.cancel.cancel();
                }
            },
            &self.cancel,
        );
        Ok(flow_state)
    }
}

pub fn open_logs(work: &str) -> Result<(), String> {
    let path = Path::new(work).join("logs");
    if !path.is_dir() {
        return Err(format!(
            "There are no build logs at {} yet.",
            path.display()
        ));
    }
    let opener = if cfg!(windows) {
        "explorer.exe"
    } else {
        "xdg-open"
    };
    let mut child = std::process::Command::new(opener)
        .arg(&path)
        .stdin(std::process::Stdio::null())
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::null())
        .spawn()
        .map_err(|error| format!("Could not open {}: {error}", path.display()))?;
    // Explorer may return 1 even when it opens the folder.
    let _ = child.wait();
    Ok(())
}
