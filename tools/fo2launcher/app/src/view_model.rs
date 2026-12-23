use std::path::{Path, PathBuf};

use fo2launcher_core::flow::{BuildProgress, Channel, ErrorKind, Event, FlowState, Step};

pub const BUILD_STAGES: [&str; 5] = ["validate", "lift", "compile", "archive", "install"];

#[derive(Default)]
pub struct InstallView {
    pub state: Option<FlowState>,
    pub release: Option<(String, Channel, bool)>,
    pub reused: bool,
    pub download: Option<DownloadProgress>,
    pub download_complete: bool,
    pub build: Option<BuildProgress>,
    pub heartbeat: Option<u32>,
    pub failed_line: Option<String>,
    checked_folder: PathBuf,
    verdict: Option<(bool, String)>,
}

pub struct DownloadProgress {
    pub asset: String,
    pub done: u64,
    pub total: Option<u64>,
}

impl DownloadProgress {
    pub fn fraction(&self) -> Option<f32> {
        self.total
            .filter(|&total| total > 0)
            .map(|total| (self.done.min(total) as f64 / total as f64) as f32)
    }
}

impl InstallView {
    pub fn new(folder: PathBuf) -> Self {
        Self {
            checked_folder: folder,
            ..Self::default()
        }
    }

    pub fn apply(&mut self, event: Event) {
        match event {
            Event::StepStarted(step) => self.state = Some(FlowState::Running(step)),
            Event::Resolved {
                tag,
                channel,
                fell_back,
            } => self.release = Some((tag, channel, fell_back)),
            Event::KitReused { .. } => self.reused = true,
            Event::Downloading { asset, done, total } => {
                self.download = Some(DownloadProgress { asset, done, total });
            }
            Event::GameChecked { ok, message } => {
                let message = if ok { message } else { failed_line(&message) };
                self.verdict = Some((ok, message));
            }
            Event::Build(progress) if progress.stage == "failed" => {
                self.failed_line = Some(failed_line(&progress.message));
            }
            Event::Build(progress) if progress.heartbeat_seconds.is_some() => {
                self.heartbeat = progress.heartbeat_seconds;
                if self
                    .build
                    .as_ref()
                    .is_none_or(|last| last.stage != progress.stage)
                {
                    self.build = Some(progress);
                }
            }
            Event::Build(progress) => {
                self.heartbeat = None;
                self.build = Some(progress);
            }
            Event::StepFinished(Step::Download) => self.download_complete = true,
            Event::StepFinished(_) => {}
            Event::Finished(state) => self.state = Some(state),
        }
    }

    pub fn verdict(&self, folder: &Path) -> Option<(bool, &str)> {
        if self.checked_folder != folder {
            return None;
        }
        self.verdict.as_ref().map(|(ok, text)| (*ok, text.as_str()))
    }

    pub fn status(&self) -> Option<&'static str> {
        Some(match self.state.as_ref()? {
            FlowState::Idle => return None,
            FlowState::Running(step) => match step {
                Step::Resolve => "Looking up the release…",
                Step::Download => "Downloading the kit…",
                Step::Verify => "Verifying and unpacking the kit…",
                Step::Activate => "Activating the verified kit…",
                Step::CheckGame => "Checking the game folder…",
                Step::Build => "Building the game…",
                Step::Ready => "Finishing the installation…",
            },
            FlowState::Ready { .. } => "The build is ready to play.",
            FlowState::Cancelled { .. } => "The operation was cancelled. Run it again to resume.",
            FlowState::Failed { step, kind, .. } => match kind {
                ErrorKind::Network => "Could not reach the release service or download the kit.",
                ErrorKind::Verify => "The kit did not pass verification.",
                ErrorKind::Store => "Could not access or update the kit store.",
                ErrorKind::Game if *step == Step::CheckGame => {
                    "Choose a supported game folder and try again."
                }
                ErrorKind::Game => "The installed game could not be found.",
                ErrorKind::Build if *step == Step::CheckGame => {
                    "The builder could not check the game folder."
                }
                ErrorKind::Build => "The game could not be built.",
                _ => "The launcher could not finish this operation.",
            },
        })
    }

    pub fn error_detail(&self) -> Option<&str> {
        let FlowState::Failed { message, .. } = self.state.as_ref()? else {
            return None;
        };
        // The builder's line and the check verdict are shown in their own sections.
        let duplicate = self
            .failed_line
            .as_deref()
            .is_some_and(|line| line.strip_prefix("failed - ") == Some(message.as_str()))
            || self.verdict.as_ref().is_some_and(|(ok, line)| {
                !ok && line.strip_prefix("failed - ") == Some(message.as_str())
            });
        (!duplicate && !message.is_empty()).then_some(message)
    }
}

fn failed_line(message: &str) -> String {
    format!("failed - {message}")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn pending_game_stays_unchecked_through_release_and_activation() {
        let game = Path::new("My Game");
        let mut view = InstallView::new(game.into());
        view.apply(Event::Resolved {
            tag: "nightly".into(),
            channel: Channel::Nightly,
            fell_back: true,
        });
        view.apply(Event::KitReused {
            tag: "nightly".into(),
        });
        view.apply(Event::StepFinished(Step::Activate));
        assert!(view.reused);
        assert_eq!(
            view.release,
            Some(("nightly".into(), Channel::Nightly, true))
        );
        assert_eq!(view.verdict(game), None);
        view.apply(Event::GameChecked {
            ok: true,
            message: "Ready to build.".into(),
        });
        assert_eq!(view.verdict(game), Some((true, "Ready to build.")));
        assert_eq!(view.verdict(Path::new("Other Game")), None);
    }

    #[test]
    fn download_meter_uses_current_asset_and_handles_unknown_size() {
        let mut view = InstallView::default();
        for (total, fraction) in [
            (None, None),
            (Some(0), None),
            (Some(20), Some(0.5)),
            (Some(1), Some(1.0)),
        ] {
            view.apply(Event::Downloading {
                asset: "kit".into(),
                done: 10,
                total,
            });
            assert_eq!(view.download.as_ref().unwrap().fraction(), fraction);
        }
        view.apply(Event::Downloading {
            asset: "manifest".into(),
            done: 0,
            total: Some(40),
        });
        view.apply(Event::StepFinished(Step::Download));
        assert_eq!(view.download.as_ref().unwrap().asset, "manifest");
        assert!(view.download_complete);
    }

    #[test]
    fn heartbeat_preserves_stage_progress_and_failed_line_survives_terminal_state() {
        let mut view = InstallView::default();
        view.apply(Event::StepStarted(Step::Build));
        for (percent, heartbeat_seconds) in [(Some(18), None), (None, Some(30))] {
            view.apply(Event::Build(BuildProgress {
                stage: "compile".into(),
                percent,
                message: "Compiling".into(),
                heartbeat_seconds,
            }));
        }
        assert_eq!(view.build.as_ref().unwrap().percent, Some(18));
        assert_eq!(view.heartbeat, Some(30));
        let message = "a file was missing  ".to_string();
        view.apply(Event::Build(BuildProgress {
            stage: "failed".into(),
            percent: None,
            message: message.clone(),
            heartbeat_seconds: None,
        }));
        view.apply(Event::Finished(FlowState::Failed {
            step: Step::Build,
            kind: ErrorKind::Build,
            message,
        }));
        assert_eq!(
            view.failed_line.as_deref(),
            Some("failed - a file was missing  ")
        );
        assert_eq!(view.error_detail(), None);
        assert_eq!(view.status(), Some("The game could not be built."));
    }

    #[test]
    fn rejected_check_and_cancellation_have_distinct_status() {
        let game = Path::new("Game");
        let mut view = InstallView::new(game.into());
        view.apply(Event::GameChecked {
            ok: false,
            message: "Wrong version".into(),
        });
        view.apply(Event::Finished(FlowState::Failed {
            step: Step::CheckGame,
            kind: ErrorKind::Game,
            message: "Wrong version".into(),
        }));
        assert_eq!(view.verdict(game), Some((false, "failed - Wrong version")));
        assert_eq!(view.error_detail(), None);
        view.apply(Event::Finished(FlowState::Cancelled { step: Step::Build }));
        assert_eq!(
            view.status(),
            Some("The operation was cancelled. Run it again to resume.")
        );
    }

    #[test]
    fn ready_requires_the_terminal_event() {
        let mut view = InstallView::default();
        view.apply(Event::StepStarted(Step::Ready));
        view.apply(Event::StepFinished(Step::Ready));
        assert_eq!(view.status(), Some("Finishing the installation…"));
        let ready = FlowState::Ready {
            exe: "Install/game".into(),
        };
        view.apply(Event::Finished(ready.clone()));
        assert_eq!(view.state, Some(ready));
        assert_eq!(view.status(), Some("The build is ready to play."));
    }
}
