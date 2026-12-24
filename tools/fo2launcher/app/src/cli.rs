use std::cell::Cell;
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use std::process::ExitCode;

use fo2launcher_core::detect::{check_prerequisites, RealSystem};
use fo2launcher_core::download::KitDownloader;
use fo2launcher_core::feed::GitHubFeed;
use fo2launcher_core::flow::{
    headless_install, parse_headless_args, BuildPaths, BuildProgress, BuildRunner, CancelToken,
    ErrorKind, Flow, FlowConfig, FlowError, FlowState, KitHandle, Outcome, ReleaseRequest,
    RunResult, Step,
};
use fo2launcher_core::kits::DiskKitStore;
use fo2launcher_core::paths::{self, Dirs, Settings};
use fo2launcher_core::runner::ProcessBuildRunner;
use fo2launcher_core::update::{self, Placement, Target, UpdateCheck, UpdateOffer};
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

pub(crate) fn apply_launcher_update(
    offer: &UpdateOffer,
    target: Result<Target, String>,
    dirs: &Dirs,
) -> Result<Placement, FlowError> {
    if target
        .as_ref()
        .is_ok_and(|target| !target.matches_commit(crate::OWN_COMMIT))
    {
        return Ok(Placement::Stale {
            reason: "The running launcher's file has already changed.".into(),
        });
    }
    let target = match target.and_then(|target| {
        update::preflight(&target)?;
        Ok(target)
    }) {
        Ok(target) => target,
        Err(reason) => {
            return Ok(Placement::LinkOnly {
                page_url: offer.page_url.clone(),
                reason,
            })
        }
    };
    let verified =
        update::download_and_verify(offer, Path::new(&dirs.downloads_dir()), &CancelToken::new())?;
    update::place(&verified, offer, &target)
}

pub fn launcher_update(args: &[String], dirs: &Dirs) -> Result<ExitCode, String> {
    let check_only = args[0] == "--check-update";
    let mut request = ReleaseRequest::default();
    let mut restart = false;
    let mut options = args[1..].iter();
    while let Some(flag) = options.next() {
        match flag.as_str() {
            "--channel" => {
                return Err(
                    "--channel was removed: the launcher reads only the newest published vX.Y.Z release"
                        .into(),
                )
            }
            "--release" if check_only && request.tag.is_none() => {
                request.tag = Some(
                    options
                        .next()
                        .filter(|tag| !tag.starts_with('-'))
                        .ok_or("--release requires a release tag")?
                        .clone(),
                );
            }
            "--restart" if !check_only && !restart => restart = true,
            _ => return Err(format!("Unexpected update argument {flag}")),
        }
    }
    let target = (!check_only).then(update::target_for_running_launcher);
    let check = update::check(
        &GitHubFeed::default(),
        &request,
        crate::OWN_COMMIT,
        &CancelToken::new(),
    );
    let line = |reason: &str| reason.split_whitespace().collect::<Vec<_>>().join(" ");
    match check {
        UpdateCheck::UpToDate => {
            println!("update: none (same commit)");
            Ok(ExitCode::SUCCESS)
        }
        UpdateCheck::NotNewer { reason } => {
            println!("update: none ({})", line(&reason));
            Ok(if check_only {
                ExitCode::SUCCESS
            } else {
                ExitCode::FAILURE
            })
        }
        UpdateCheck::Unavailable { reason } => {
            println!("update: unavailable ({})", line(&reason));
            Ok(if check_only {
                ExitCode::SUCCESS
            } else {
                ExitCode::FAILURE
            })
        }
        UpdateCheck::Offer(offer) if check_only => {
            println!("update: available {} {}", offer.tag, offer.commit);
            Ok(ExitCode::SUCCESS)
        }
        UpdateCheck::Offer(offer) => {
            let placement =
                apply_launcher_update(&offer, target.expect("self-update checked target"), dirs)
                    .map_err(|error| error.message)?;
            let path = match placement {
                Placement::Replaced { path } => path,
                Placement::ReplacedButNotDurable { path, detail } => {
                    eprintln!("Launcher replaced, but could not confirm durability: {detail}");
                    path
                }
                Placement::Stale { reason } => return Err(reason),
                Placement::LinkOnly { page_url, reason } => {
                    println!("link-only: {page_url}");
                    eprintln!("{reason}");
                    return Ok(ExitCode::FAILURE);
                }
            };
            println!("{}", path.display());
            if restart {
                let original = std::env::args_os().skip(1).collect::<Vec<_>>();
                update::restart(&path, &original, crate::OWN_COMMIT)
                    .map_err(|error| error.message)?;
            }
            Ok(ExitCode::SUCCESS)
        }
    }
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
        verifier: &ArchiveKitVerifier::default(),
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

#[cfg(test)]
mod tests {
    use super::*;
    use fo2launcher_core::flow::Asset;

    #[test]
    fn the_removed_channel_flag_is_a_usage_error_before_any_network_use() {
        let dirs = Dirs::under_root("/nonexistent-fo2-test-root");
        for command in ["--check-update", "--self-update"] {
            let args = [command.to_string(), "--channel".into(), "stable".into()];
            let error = launcher_update(&args, &dirs).unwrap_err();
            assert!(error.contains("--channel was removed"), "{error}");
        }
        let args = ["--headless-install", "--channel", "nightly", "--game", "g"].map(String::from);
        assert!(install(&args).is_err());
    }

    #[test]
    fn link_only_does_not_download_with_an_unsafe_target() {
        let asset = Asset {
            name: "unreachable".into(),
            url: "http://127.0.0.1:1".into(),
            size: 1,
        };
        let offer = UpdateOffer {
            tag: "v0.2.0".into(),
            commit: "a".repeat(40),
            asset: asset.clone(),
            sums: asset,
            expected_sha256: "b".repeat(64),
            page_url: "https://github.com/akifreak/FlatOut-2-Reversed/releases/tag/v0.2.0".into(),
        };
        let result = apply_launcher_update(
            &offer,
            Err("Unsafe launcher folder".into()),
            &Dirs::system(),
        )
        .unwrap();
        assert_eq!(
            result,
            Placement::LinkOnly {
                page_url: offer.page_url,
                reason: "Unsafe launcher folder".into(),
            }
        );
    }
}
