mod screens;

use std::path::{Path, PathBuf};
use std::sync::mpsc::{self, TryRecvError};
use std::time::Duration;

use fo2launcher_core::feed::GitHubFeed;
use fo2launcher_core::flow::{
    CancelToken, Channel, ErrorKind, Event, FlowState, ReleaseRequest, Step,
};
use fo2launcher_core::update::{self, Placement, UpdateCheck};
use fo2launcher_core::{paths::Settings, play};
use gpui::{prelude::*, App, Context, Entity, Window};

use crate::view_model::{InstallView, LauncherUpdate, OfferedUpdate};

use super::text_field::TextField;
use super::worker::{self, Install, LocalState, Update};

struct Running {
    cancel: CancelToken,
    kill: CancelToken,
}

pub struct Launcher {
    smoke: bool,
    local: Option<LocalState>,
    feed: GitHubFeed,
    game: Entity<TextField>,
    tag: Entity<TextField>,
    work: Entity<TextField>,
    out: Entity<TextField>,
    channel: Option<Channel>,
    install: InstallView,
    run: Option<Running>,
    confirm_close: bool,
    close_after_run: bool,
    browsing: bool,
    saving: bool,
    playing: bool,
    settings_open: bool,
    licences_open: bool,
    notice_lines: Vec<&'static str>,
    settings_message: Option<String>,
    play_message: Option<String>,
    logs_message: Option<String>,
    launcher_update: LauncherUpdate,
    update_discovery: Option<CancelToken>,
    update_dismissed: bool,
    updated_from: Option<String>,
    recovery_notice: Option<String>,
}

impl Launcher {
    pub fn new(
        smoke: bool,
        channel: Option<Channel>,
        updated_from: Option<String>,
        recovery_notice: Option<String>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> Self {
        let mut view = Self {
            smoke,
            local: None,
            feed: GitHubFeed::default(),
            game: cx.new(|cx| TextField::new("Path to your FlatOut 2 folder", cx)),
            tag: cx.new(|cx| TextField::new("Latest release", cx)),
            work: cx.new(|cx| TextField::new("Path to the work folder", cx)),
            out: cx.new(|cx| TextField::new("Path to the install folder", cx)),
            channel,
            install: InstallView::default(),
            run: None,
            confirm_close: false,
            close_after_run: false,
            browsing: false,
            saving: false,
            playing: false,
            settings_open: false,
            licences_open: false,
            notice_lines: Vec::new(),
            settings_message: None,
            play_message: None,
            logs_message: None,
            launcher_update: LauncherUpdate::default(),
            update_discovery: None,
            update_dismissed: false,
            updated_from,
            recovery_notice,
        };
        if !smoke {
            cx.observe(&view.game, |_, _, cx| cx.notify()).detach();
            cx.observe(&view.out, |_, _, cx| cx.notify()).detach();
            let entity = cx.weak_entity();
            window.on_window_should_close(cx, move |_, cx| {
                entity
                    .update(cx, |view, cx| {
                        if matches!(view.launcher_update, LauncherUpdate::Working) {
                            return false;
                        }
                        if view.run.is_none() {
                            return true;
                        }
                        view.confirm_close = !view.close_after_run;
                        cx.notify();
                        false
                    })
                    .unwrap_or(true)
            });
            let task = cx.background_spawn(async { worker::discover() });
            cx.spawn_in(window, async move |entity, cx| {
                let local = task.await;
                let _ = cx.update(|window, cx| {
                    entity.update(cx, |view, cx| {
                        view.game.update(cx, |field, cx| {
                            field.set(local.settings.game.clone(), window, cx)
                        });
                        view.work.update(cx, |field, cx| {
                            field.set(local.settings.work.clone(), window, cx)
                        });
                        view.out.update(cx, |field, cx| {
                            field.set(local.settings.out.clone(), window, cx)
                        });
                        view.local = Some(local);
                        cx.notify();
                    })
                });
            })
            .detach();
            view.discover_update(cx);
        }
        view
    }

    fn inputs_enabled(&self) -> bool {
        self.local.is_some()
            && self.run.is_none()
            && !self.saving
            && !self.playing
            && !self.confirm_close
            && !matches!(self.launcher_update, LauncherUpdate::Working)
    }

    fn set_channel(&mut self, channel: Option<Channel>, cx: &mut Context<Self>) {
        if self.channel != channel {
            self.channel = channel;
            self.discover_update(cx);
            cx.notify();
        }
    }

    fn discover_update(&mut self, cx: &mut Context<Self>) {
        if !LauncherUpdate::discovery_allowed(self.updated_from.as_deref(), self.update_dismissed) {
            return;
        }
        if let Some(previous) = self.update_discovery.take() {
            previous.cancel();
        }
        self.launcher_update = LauncherUpdate::Hidden;
        let cancel = CancelToken::new();
        self.update_discovery = Some(cancel.clone());
        let worker_cancel = cancel.clone();
        let request = ReleaseRequest {
            channel: self.channel,
            tag: None,
        };
        let feed = self.feed.clone();
        let task = cx.background_spawn(async move {
            let target = update::target_for_running_launcher();
            let check = update::check(&feed, &request, crate::OWN_COMMIT, &worker_cancel);
            (check, target)
        });
        cx.spawn(async move |entity, cx| {
            let (check, target) = task.await;
            let _ = entity.update(cx, |view, cx| {
                if cancel.is_cancelled() || view.update_dismissed {
                    return;
                }
                view.update_discovery = None;
                if let UpdateCheck::Offer(offer) = check {
                    view.launcher_update =
                        LauncherUpdate::Offer(Box::new(OfferedUpdate { offer, target }));
                    cx.notify();
                }
            });
        })
        .detach();
    }

    fn dismiss_update(&mut self, cx: &mut Context<Self>) {
        self.update_dismissed = true;
        self.launcher_update = LauncherUpdate::Hidden;
        cx.notify();
    }

    fn update_launcher(&mut self, cx: &mut Context<Self>) {
        if !self.inputs_enabled() {
            return;
        }
        let Some(local) = &self.local else { return };
        let LauncherUpdate::Offer(offered) = std::mem::take(&mut self.launcher_update) else {
            return;
        };
        let OfferedUpdate { offer, target } = *offered;
        self.launcher_update = LauncherUpdate::Working;
        let dirs = local.dirs.clone();
        let task = cx.background_spawn(async move {
            let result = crate::cli::apply_launcher_update(&offer, target, &dirs);
            (result, offer.asset.name)
        });
        cx.spawn(async move |entity, cx| {
            let (result, asset) = task.await;
            let _ = entity.update(cx, |view, cx| {
                view.launcher_update = match result {
                    Ok(placement) => {
                        if let Placement::Replaced { path }
                        | Placement::ReplacedButNotDurable { path, .. } = &placement
                        {
                            if let Placement::ReplacedButNotDurable { detail, .. } = &placement {
                                eprintln!(
                                    "Launcher replaced, but could not confirm durability: {detail}"
                                );
                            }
                            let args = std::env::args_os().skip(1).collect::<Vec<_>>();
                            match update::restart(path, &args, crate::OWN_COMMIT) {
                                Ok(()) => cx.quit(),
                                Err(error) => {
                                    view.launcher_update = LauncherUpdate::Message(error.message);
                                    cx.notify();
                                    return;
                                }
                            }
                        }
                        LauncherUpdate::from_placement(placement, asset)
                    }
                    Err(error) => LauncherUpdate::Message(error.message),
                };
                cx.notify();
            });
        })
        .detach();
        cx.notify();
    }

    fn settings(&self, cx: &App) -> Option<Settings> {
        let mut settings = self.local.as_ref()?.settings.clone();
        settings.game.clone_from(&self.game.read(cx).text);
        settings.work.clone_from(&self.work.read(cx).text);
        settings.out.clone_from(&self.out.read(cx).text);
        Some(settings)
    }

    fn start_install(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if !self.inputs_enabled() {
            return;
        }
        let (Some(local), Some(settings)) = (&self.local, self.settings(cx)) else {
            return;
        };
        let tag = self.tag.read(cx).text.trim();
        let request = ReleaseRequest {
            channel: self.channel,
            tag: (!tag.is_empty()).then(|| tag.into()),
        };
        self.install = InstallView::new(PathBuf::from(&settings.game));
        self.play_message = None;
        self.logs_message = None;
        self.settings_message = None;

        let operation = Install {
            dirs: local.dirs.clone(),
            settings,
            request,
            cancel: CancelToken::new(),
            kill: CancelToken::new(),
        };
        let running = Running {
            cancel: operation.cancel.clone(),
            kill: operation.kill.clone(),
        };
        let feed = self.feed.clone();
        let (sender, receiver) = mpsc::sync_channel(256);
        if let Err(error) = std::thread::Builder::new()
            .name("fo2-install".into())
            .spawn(move || {
                operation.run(&feed, sender);
            })
        {
            self.install.apply(Event::Finished(FlowState::Failed {
                step: Step::Resolve,
                kind: ErrorKind::Other,
                message: format!("Could not start the installation worker: {error}"),
            }));
            cx.notify();
            return;
        }
        self.run = Some(running);
        cx.notify();
        let timer = cx.background_executor().clone();
        cx.spawn_in(window, async move |entity, cx| {
            loop {
                let updated = cx.update(|window, cx| entity.update(cx, |view, cx| {
                    let mut changed = false;
                    // Bound one batch even if the builder produces lines faster than we can paint.
                    for _ in 0..256 {
                        match receiver.try_recv() {
                            Ok(Update::Progress(event)) => {
                                view.progress(event);
                                changed = true;
                            }
                            Ok(Update::Done { state, active }) => {
                                if let Some(local) = &mut view.local {
                                    local.active = active;
                                    if let FlowState::Ready { exe } = &state {
                                        local.playable = Some(exe.clone());
                                    }
                                }
                                view.finish(state, window, cx);
                                return false;
                            }
                            Err(TryRecvError::Disconnected) => {
                                let step = match view.install.state {
                                    Some(FlowState::Running(step)) => step,
                                    _ => Step::Resolve,
                                };
                                view.finish(FlowState::Failed {
                                    step, kind: ErrorKind::Other,
                                    message: "The installation worker stopped before reporting a result.".into(),
                                }, window, cx);
                                return false;
                            }
                            Err(TryRecvError::Empty) => break,
                        }
                    }
                    if changed {
                        cx.notify();
                    }
                    true
                }));
                if !matches!(updated, Ok(Ok(true))) {
                    break;
                }
                timer.timer(Duration::from_millis(50)).await;
            }
        }).detach();
    }

    fn progress(&mut self, event: Event) {
        // The build may replace files in the install directory. Do not offer
        // its earlier executable after it has started modifying the install.
        if matches!(&event, Event::Build(p) if p.stage == "install") {
            if let Some(local) = &mut self.local {
                local.playable = None;
            }
        }
        self.install.apply(event);
    }

    fn finish(&mut self, state: FlowState, window: &mut Window, cx: &mut Context<Self>) {
        self.install.apply(Event::Finished(state));
        self.run = None;
        self.confirm_close = false;
        if self.close_after_run {
            window.remove_window();
        } else {
            cx.notify();
        }
    }

    fn cancel(&mut self, cx: &mut Context<Self>) {
        if let Some(run) = &self.run {
            run.cancel.cancel();
            cx.notify();
        }
    }

    fn save_settings(&mut self, cx: &mut Context<Self>) {
        if !self.inputs_enabled() {
            return;
        }
        let (Some(local), Some(settings)) = (&self.local, self.settings(cx)) else {
            return;
        };
        self.saving = true;
        self.settings_message = None;
        let dirs = local.dirs.clone();
        let task = cx.background_spawn(async move { worker::save(&dirs, &settings) });
        cx.spawn(async move |entity, cx| {
            let result = task.await;
            let _ = entity.update(cx, |view, cx| {
                view.saving = false;
                view.settings_message =
                    Some(result.err().unwrap_or_else(|| "Settings saved.".into()));
                cx.notify();
            });
        })
        .detach();
        cx.notify();
    }

    fn playable<'a>(&self, cx: &'a App) -> Option<&'a Path> {
        let exe = self.local.as_ref()?.playable.as_deref()?;
        let out = Path::new(&self.out.read(cx).text);
        (exe.parent() == Some(out)).then_some(out)
    }

    fn play(&mut self, cx: &mut Context<Self>) {
        if !self.inputs_enabled() {
            return;
        }
        let Some(out) = self.playable(cx).map(Path::to_path_buf) else {
            return;
        };
        self.playing = true;
        self.play_message = None;
        let task = cx.background_spawn(async move { play::launch_game(&out, None) });
        cx.spawn(async move |entity, cx| {
            let result = task.await;
            let _ = entity.update(cx, |view, cx| {
                view.playing = false;
                view.play_message = Some(
                    result
                        .err()
                        .map_or_else(|| "Game started.".into(), |error| error.message),
                );
                cx.notify();
            });
        })
        .detach();
        cx.notify();
    }

    fn logs(&mut self, cx: &mut Context<Self>) {
        let work = self.work.read(cx).text.clone();
        let task = cx.background_spawn(async move { worker::open_logs(&work) });
        cx.spawn(async move |entity, cx| {
            let result = task.await;
            let _ = entity.update(cx, |view, cx| {
                view.logs_message = result.err();
                cx.notify();
            });
        })
        .detach();
    }
}
