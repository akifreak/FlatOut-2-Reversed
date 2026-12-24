use std::path::Path;

use fo2launcher_core::flow::{Channel, FlowState, Step};
use fo2launcher_core::space::format_bytes;
use gpui::{
    div, prelude::*, px, relative, rgb, uniform_list, ClipboardItem, Context, Div, ElementId,
    Entity, ListHorizontalSizingBehavior, Render, SharedString, Stateful, Window,
};

use crate::view_model::{LauncherUpdate, BUILD_STAGES};

use super::{Launcher, TextField};

const BACKGROUND: u32 = 0x111924;
const PANEL: u32 = 0x1b2939;
const TEXT: u32 = 0xf0f4f8;
const MUTED: u32 = 0xb9c9dc;
const ACCENT: u32 = 0x71ddca;
const ERROR: u32 = 0xffc6b5;

impl Render for Launcher {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let notices = self.licences_open && !self.confirm_close && !self.close_after_run;
        div()
            .size_full()
            .flex()
            .flex_col()
            .text_color(rgb(TEXT))
            .text_sm()
            .bg(rgb(BACKGROUND))
            .on_key_down(|event, window, cx| {
                if event.keystroke.key == "tab" {
                    if event.keystroke.modifiers.shift {
                        window.focus_prev(cx);
                    } else {
                        window.focus_next(cx);
                    }
                    cx.stop_propagation();
                }
            })
            .when(self.smoke, |root| {
                // The X11 software presentation probe samples the top-left
                // margin. Give it a colour unique to this run mode.
                root.child(div().h(px(48.)).bg(rgb(super::super::SMOKE_COLOR)))
            })
            .child(self.header(cx))
            .children(self.update_panel(cx))
            .when(self.confirm_close || self.close_after_run, |root| {
                root.child(self.close_panel(cx))
            })
            .when(!notices, |root| root.child(self.status_panel()))
            .child(if notices {
                self.licences(cx).into_any_element()
            } else {
                self.setup(cx).into_any_element()
            })
    }
}

impl Launcher {
    fn update_panel(&self, cx: &mut Context<Self>) -> Option<Div> {
        let message = self.launcher_update.text(self.run.is_some());
        if message.is_none() && self.updated_from.is_none() && self.recovery_notice.is_none() {
            return None;
        }
        let mut panel = div().px_6().py_2().flex().flex_col().gap_2();
        if let Some(commit) = &self.updated_from {
            panel = panel.child(format!("Updated from {}", &commit[..12]));
        }
        if let Some(notice) = &self.recovery_notice {
            panel = panel.child(div().text_color(rgb(ERROR)).child(notice.clone()));
        }
        if let Some(message) = message {
            panel = panel.child(message);
            match &self.launcher_update {
                LauncherUpdate::Offer(_) => {
                    panel = panel.child(
                        row()
                            .child(button(
                                "update-launcher",
                                "Update",
                                self.inputs_enabled(),
                                false,
                                cx,
                                |view, _, cx| view.update_launcher(cx),
                            ))
                            .child(button(
                                "dismiss-launcher-update",
                                "Not now",
                                true,
                                false,
                                cx,
                                |view, _, cx| view.dismiss_update(cx),
                            )),
                    );
                }
                LauncherUpdate::LinkOnly { page_url, .. } => {
                    let url = page_url.clone();
                    panel = panel.child(button(
                        "launcher-release-page",
                        "Open release page",
                        true,
                        false,
                        cx,
                        move |_, _, cx| cx.open_url(&url),
                    ));
                }
                _ => {}
            }
        }
        Some(panel)
    }

    fn header(&self, cx: &mut Context<Self>) -> Div {
        div()
            .flex()
            .items_center()
            .justify_between()
            .gap_3()
            .px_6()
            .py_4()
            .border_b_1()
            .border_color(rgb(0x304153))
            .child(
                div()
                    .child(
                        div()
                            .text_xl()
                            .font_weight(gpui::FontWeight::SEMIBOLD)
                            .child("FlatOut 2 Recomp"),
                    )
                    .child(muted("LAUNCHER")),
            )
            .child(button(
                "licences",
                if self.licences_open {
                    "Back to launcher"
                } else {
                    "Licences"
                },
                !self.confirm_close && !self.close_after_run,
                self.licences_open,
                cx,
                |view, _, cx| {
                    view.licences_open = !view.licences_open;
                    if view.licences_open && view.notice_lines.is_empty() {
                        view.notice_lines = crate::NOTICES.lines().collect();
                    }
                    cx.notify();
                },
            ))
    }

    fn setup(&self, cx: &mut Context<Self>) -> Stateful<Div> {
        div()
            .id("setup")
            .flex_1()
            .min_h_0()
            .overflow_y_scroll()
            .child(
                div()
                    .flex()
                    .flex_col()
                    .gap_3()
                    .p_6()
                    .child(self.game_screen(cx))
                    .child(self.channel_screen(cx))
                    .child(self.download_screen(cx))
                    .child(self.build_screen(cx))
                    .child(self.play_screen(cx))
                    .child(self.settings_screen(cx)),
            )
    }

    fn game_screen(&self, cx: &mut Context<Self>) -> Div {
        let enabled = self.inputs_enabled();
        let folder = self.game.read(cx).text.as_str();
        let mut section = section("1. Game folder")
            .child(muted(
                "Use your own FlatOut 2 installation. The files in that folder are read only.",
            ))
            .child(row().child(field(&self.game, enabled, cx)).child(button(
                "browse",
                if self.browsing {
                    "Hide choices"
                } else {
                    "Browse"
                },
                enabled,
                self.browsing,
                cx,
                |view, window, cx| {
                    view.browsing = !view.browsing;
                    if view.browsing {
                        window.focus(&view.game.read(cx).focus.clone(), cx);
                    }
                    cx.notify();
                },
            )));
        let Some(local) = &self.local else {
            return section.child(muted("Looking for Steam and GOG installations…"));
        };
        let verdict = self.install.verdict(Path::new(&self.game.read(cx).text));
        section = section.child(muted(match verdict {
            Some((true, _)) => "Game folder accepted",
            Some((false, _)) => "Game folder rejected",
            None => "Game folder: not checked yet",
        }));
        if local.candidates.is_empty() {
            return section.child(muted(if self.browsing {
                "No Steam or GOG installation was detected. Type or paste the full folder path above."
            } else {
                "No Steam or GOG installation was detected."
            }));
        }
        if !self.browsing {
            return section.child(muted(format!(
                "{} detected installation(s).",
                local.candidates.len()
            )));
        }
        section = section.child(muted(
            "Type or paste the full folder path above, or choose a detected installation below.",
        ));
        let candidates = local
            .candidates
            .iter()
            .enumerate()
            .map(|(index, candidate)| (index, candidate.clone(), candidate.path == folder))
            .collect::<Vec<_>>();
        section
            .child(muted("Detected installations"))
            .children(candidates.into_iter().map(|(index, candidate, selected)| {
                let path = candidate.path;
                button(
                    ("candidate", index),
                    format!("{} · {path}", candidate.source),
                    enabled,
                    selected,
                    cx,
                    move |view, window, cx| {
                        view.game
                            .update(cx, |field, cx| field.set(path.clone(), window, cx));
                        view.browsing = false;
                        cx.notify();
                    },
                )
            }))
    }

    fn channel_screen(&self, cx: &mut Context<Self>) -> Div {
        let enabled = self.inputs_enabled();
        let buttons = [
            (None, "Automatic"),
            (Some(Channel::Stable), "Stable"),
            (Some(Channel::Nightly), "Nightly"),
        ];
        let mut section = section("2. Release channel")
            .child(row().children(buttons.map(|(channel, label)| {
                button(
                    label,
                    label,
                    enabled,
                    self.channel == channel,
                    cx,
                    move |view, _, cx| {
                        view.set_channel(channel, cx);
                    },
                )
            })))
            .child(muted(
                "Automatic uses stable when available and nightly otherwise.",
            ))
            .child(muted("Release tag (optional)"))
            .child(field(&self.tag, enabled, cx));
        if let Some((tag, channel, fell_back)) = &self.install.release {
            let note = if *fell_back {
                " · No stable release is available yet."
            } else {
                ""
            };
            section = section.child(format!(
                "Last resolved release: {tag} ({}){note}",
                channel.name()
            ));
        }
        section.child(muted(
            match self.local.as_ref().and_then(|local| local.active.as_ref()) {
                Some(id) => format!("Installed kit: {id}"),
                None => "Installed kit: none found".into(),
            },
        ))
    }

    fn download_screen(&self, cx: &mut Context<Self>) -> Div {
        let has_kit = self
            .local
            .as_ref()
            .is_some_and(|local| local.active.is_some());
        let label = if has_kit {
            "Check for updates and build"
        } else {
            "Download and build"
        };
        let enabled = self.inputs_enabled() && !self.game.read(cx).text.trim().is_empty();
        let mut section = section("3. Download and check")
            .child(muted(
                "The launcher verifies the kit, then checks your game folder before building.",
            ))
            .child(
                row()
                    .child(button(
                        "install",
                        label,
                        enabled,
                        enabled,
                        cx,
                        |view, window, cx| view.start_install(window, cx),
                    ))
                    .when(
                        self.run.is_some()
                            && self.install.state != Some(FlowState::Running(Step::Build)),
                        |row| row.child(self.cancel_button("cancel-download", cx)),
                    ),
            );
        if self.install.reused {
            section = section.child("Using the verified kit already on disk.");
        } else if let Some(progress) = &self.install.download {
            let bytes = format_bytes(progress.done);
            let amount = progress.total.map_or(bytes.clone(), |total| {
                format!("{bytes} of {}", format_bytes(total))
            });
            let fraction = if self.install.download_complete {
                Some(1.)
            } else {
                progress.fraction()
            };
            section = section
                .child(muted(if self.install.download_complete {
                    "Kit download complete.".into()
                } else {
                    format!("{} · {amount}", progress.asset)
                }))
                .child(meter(fraction));
        } else if self.install.state == Some(FlowState::Running(Step::Download)) {
            section = section
                .child(muted("Waiting for download progress…"))
                .child(meter(None));
        }
        if let Some((ok, message)) = self.install.verdict(Path::new(&self.game.read(cx).text)) {
            section = section.child(
                div()
                    .text_color(rgb(if ok { ACCENT } else { ERROR }))
                    .child(message.to_owned()),
            );
        } else if self.install.state == Some(FlowState::Running(Step::CheckGame)) {
            section = section.child(muted("The builder is checking the selected folder…"));
        }
        section
    }

    fn build_screen(&self, cx: &mut Context<Self>) -> Div {
        let mut section = section("4. Build");
        let running = self.install.state == Some(FlowState::Running(Step::Build));
        let progress = self.install.build.as_ref();
        let stage = progress.map(|progress| progress.stage.as_str());
        if running || progress.is_some() {
            section = section.child(row().children(BUILD_STAGES.map(|name| {
                div()
                    .rounded_md()
                    .px_2()
                    .py_1()
                    .bg(rgb(if Some(name) == stage {
                        0x2a5457
                    } else {
                        BACKGROUND
                    }))
                    .child(name)
            })));
            if let Some(progress) = progress {
                let percent = progress
                    .percent
                    .filter(|_| BUILD_STAGES.contains(&progress.stage.as_str()));
                let stage_status = percent.map_or_else(
                    || progress.stage.clone(),
                    |percent| format!("{} · {percent}%", progress.stage),
                );
                section = section
                    .child(muted(stage_status))
                    .child(progress.message.clone());
                if BUILD_STAGES.contains(&progress.stage.as_str()) {
                    section =
                        section.child(meter(percent.map(|percent| f32::from(percent) / 100.)));
                }
            } else {
                section = section.child(meter(None));
            }
            if running {
                section = section.child(muted(self.install.heartbeat.map_or_else(
                    || "Waiting for the next progress report.".into(),
                    |seconds| format!("Current stage has been running for {seconds} s."),
                )));
            }
        } else {
            section = section.child(muted(
                "The build starts after the game folder passes the check.",
            ));
        }
        if let Some(line) = &self.install.failed_line {
            section = section.child(div().text_color(rgb(ERROR)).child(line.clone()));
        }
        section
            .child(
                row()
                    .when(running, |row| {
                        row.child(self.cancel_button("cancel-build", cx))
                    })
                    .child(button(
                        "build-logs",
                        "Open build logs",
                        self.local.is_some() && !self.confirm_close,
                        false,
                        cx,
                        |view, _, cx| view.logs(cx),
                    )),
            )
            .when_some(self.logs_message.clone(), |section, message| {
                section.child(muted(message))
            })
    }

    fn play_screen(&self, cx: &mut Context<Self>) -> Div {
        let out = self.playable(cx);
        section("5. Play")
            .child(muted(out.map_or_else(
                || "Complete a build before playing.".into(),
                |out| format!("Installed in {}", out.display()),
            )))
            .child(row().child(button(
                "play",
                if self.playing { "Starting…" } else { "Play" },
                out.is_some() && self.inputs_enabled(),
                out.is_some(),
                cx,
                |view, _, cx| view.play(cx),
            )))
            .when_some(self.play_message.clone(), |section, message| {
                section.child(muted(message))
            })
    }

    fn settings_screen(&self, cx: &mut Context<Self>) -> Div {
        let enabled = self.inputs_enabled();
        let mut panel = section("Settings").child(row().child(button(
            "settings",
            if self.settings_open {
                "Hide data paths"
            } else {
                "Data paths"
            },
            self.local.is_some() && !self.confirm_close,
            false,
            cx,
            |view, _, cx| {
                view.settings_open = !view.settings_open;
                cx.notify();
            },
        )));
        if let Some(local) = self.local.as_ref().filter(|_| self.settings_open) {
            panel = panel
                .child(muted(format!("Settings: {}", local.dirs.settings_file())))
                .child(muted(format!("Kits: {}", local.dirs.kits_dir())))
                .child(muted(format!("Downloads: {}", local.dirs.downloads_dir())))
                .child(muted(format!(
                    "Builder log: {}",
                    Path::new(&local.dirs.config).join("builder.log").display()
                )))
                .child(muted("Work folder"))
                .child(field(&self.work, enabled, cx))
                .child(muted("Install folder"))
                .child(field(&self.out, enabled, cx))
                .child(row().child(button(
                    "save-settings",
                    "Save paths",
                    enabled,
                    false,
                    cx,
                    |view, _, cx| view.save_settings(cx),
                )))
                .when_some(self.settings_message.clone(), |panel, message| {
                    panel.child(muted(message))
                });
        }
        panel
    }

    fn licences(&self, cx: &mut Context<Self>) -> Div {
        let widest = self
            .notice_lines
            .iter()
            .enumerate()
            .max_by_key(|(_, line)| line.len())
            .map(|(index, _)| index);
        div()
            .flex_1()
            .min_h_0()
            .flex()
            .flex_col()
            .gap_3()
            .p_6()
            .child(
                row()
                    .child(div().text_lg().child("Third-party licences"))
                    .child(button(
                        "copy-notices",
                        "Copy notices",
                        true,
                        false,
                        cx,
                        |_, _, cx| {
                            cx.write_to_clipboard(ClipboardItem::new_string(crate::NOTICES.into()));
                        },
                    )),
            )
            .child(
                uniform_list(
                    "notices",
                    self.notice_lines.len(),
                    cx.processor(|view, range: std::ops::Range<usize>, _, _| {
                        view.notice_lines[range]
                            .iter()
                            .map(|line| div().h(px(20.)).whitespace_nowrap().px_2().child(*line))
                            .collect()
                    }),
                )
                .with_width_from_item(widest)
                .with_horizontal_sizing_behavior(ListHorizontalSizingBehavior::Unconstrained)
                .bg(rgb(PANEL))
                .flex_1()
                .min_h_0(),
            )
    }

    fn status_panel(&self) -> Div {
        let cancelling = self
            .run
            .as_ref()
            .is_some_and(|run| run.cancel.is_cancelled());
        let status = if cancelling {
            Some("Stopping…")
        } else {
            self.install
                .status()
                .or(self.run.as_ref().map(|_| "Preparing the installation…"))
        };
        let failed = matches!(self.install.state, Some(FlowState::Failed { .. }));
        div().when_some(status, |panel, status| {
            panel
                .px_6()
                .py_2()
                .bg(rgb(if failed { 0x4c302d } else { PANEL }))
                .text_color(rgb(if failed { ERROR } else { TEXT }))
                .child(status)
                .when(
                    self.install.state == Some(FlowState::Running(Step::Build)),
                    |panel| {
                        let progress = self.install.build.as_ref();
                        let stage = progress.map_or("Starting", |progress| progress.stage.as_str());
                        let heartbeat = self.install.heartbeat.map_or_else(
                            || "Waiting for progress".into(),
                            |seconds| format!("Running for {seconds} s"),
                        );
                        panel.child(muted(format!("{stage} · {heartbeat}"))).when(
                            progress.is_none() || BUILD_STAGES.contains(&stage),
                            |panel| {
                                panel.child(meter(
                                    progress
                                        .and_then(|progress| progress.percent)
                                        .map(|percent| f32::from(percent) / 100.),
                                ))
                            },
                        )
                    },
                )
                .when_some(self.install.error_detail(), |panel, detail| {
                    panel.child(
                        div()
                            .id("error-details")
                            .max_h(px(100.))
                            .overflow_y_scroll()
                            .child(detail.to_owned()),
                    )
                })
        })
    }

    fn close_panel(&self, cx: &mut Context<Self>) -> Div {
        let panel = div()
            .flex()
            .flex_col()
            .gap_2()
            .px_6()
            .py_3()
            .bg(rgb(0x4c302d));
        if self.close_after_run {
            return panel.child("Stopping the installation before closing…");
        }
        panel
            .child("Cancel the current operation and close the launcher?")
            .child(
                row()
                    .child(button(
                        "keep-running",
                        "Keep running",
                        true,
                        true,
                        cx,
                        |view, _, cx| {
                            view.confirm_close = false;
                            cx.notify();
                        },
                    ))
                    .child(button(
                        "confirm-close",
                        "Cancel and close",
                        true,
                        false,
                        cx,
                        |view, _, cx| {
                            view.confirm_close = false;
                            view.close_after_run = true;
                            view.cancel(cx);
                        },
                    )),
            )
    }

    fn cancel_button(&self, id: &'static str, cx: &mut Context<Self>) -> Stateful<Div> {
        let stopping = self
            .run
            .as_ref()
            .is_some_and(|run| run.cancel.is_cancelled());
        let can_force = stopping && self.install.state == Some(FlowState::Running(Step::Build));
        let label = if can_force {
            "Force stop"
        } else if stopping {
            "Stopping…"
        } else {
            "Cancel"
        };
        button(
            id,
            label,
            (!stopping || can_force) && !self.confirm_close,
            false,
            cx,
            |view, _, cx| {
                if let Some(run) = view.run.as_ref().filter(|run| {
                    run.cancel.is_cancelled()
                        && view.install.state == Some(FlowState::Running(Step::Build))
                }) {
                    run.kill.cancel();
                }
                view.cancel(cx);
            },
        )
    }
}

fn section(title: &'static str) -> Div {
    div()
        .flex()
        .flex_col()
        .gap_2()
        .rounded_lg()
        .bg(rgb(PANEL))
        .p_4()
        .child(
            div()
                .text_lg()
                .font_weight(gpui::FontWeight::SEMIBOLD)
                .child(title),
        )
}

fn row() -> Div {
    div().flex().items_center().gap_2()
}

fn muted(text: impl Into<SharedString>) -> Div {
    div().text_color(rgb(MUTED)).child(text.into())
}

fn field(input: &Entity<TextField>, enabled: bool, cx: &Context<Launcher>) -> gpui::AnyElement {
    if enabled {
        input.clone().into_any_element()
    } else {
        muted(input.read(cx).text.clone())
            .flex_1()
            .min_w_0()
            .px_3()
            .py_2()
            .into_any_element()
    }
}

fn meter(fraction: Option<f32>) -> Div {
    div()
        .w_full()
        .h(px(7.))
        .bg(rgb(BACKGROUND))
        .rounded_full()
        .overflow_hidden()
        .when_some(fraction, |bar, fraction| {
            bar.child(div().w(relative(fraction)).h_full().bg(rgb(ACCENT)))
        })
}

fn button(
    id: impl Into<ElementId>,
    label: impl Into<SharedString>,
    enabled: bool,
    accent: bool,
    cx: &Context<Launcher>,
    action: impl Fn(&mut Launcher, &mut Window, &mut Context<Launcher>) + Clone + 'static,
) -> Stateful<Div> {
    let clicked = action.clone();
    div()
        .id(id)
        .rounded_md()
        .px_3()
        .py_2()
        .bg(rgb(if enabled && accent {
            0x27635e
        } else {
            0x2b4057
        }))
        .text_color(rgb(if enabled { TEXT } else { 0x9caabd }))
        .child(label.into())
        .when(enabled, |button| {
            button
                .focusable()
                .tab_index(0)
                .cursor_pointer()
                .hover(|style| style.bg(rgb(0x3c596d)))
                .focus(|style| style.bg(rgb(0x426678)))
                .on_click(cx.listener(move |view, _, window, cx| clicked(view, window, cx)))
                .on_key_down(
                    cx.listener(move |view, event: &gpui::KeyDownEvent, window, cx| {
                        if !event.is_held
                            && matches!(event.keystroke.key.as_str(), "enter" | "space")
                        {
                            action(view, window, cx);
                            cx.stop_propagation();
                        }
                    }),
                )
        })
}
