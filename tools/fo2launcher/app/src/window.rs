#[cfg(target_os = "linux")]
mod presentation;

use std::cell::RefCell;
use std::rc::Rc;

use gpui::{
    div, prelude::*, px, rgb, size, App, Bounds, Context, Render, Window, WindowBounds,
    WindowOptions,
};

const SMOKE_COLOR: u32 = 0x1bc7d7;

struct Launcher {
    pressed: bool,
    smoke: bool,
}

impl Render for Launcher {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        div()
            .size_full()
            .flex()
            .flex_col()
            .justify_center()
            .items_center()
            .gap_4()
            .bg(rgb(if self.smoke { SMOKE_COLOR } else { 0x171b23 }))
            .text_color(rgb(0xf0f0f0))
            .child("FlatOut 2 Recomp Launcher")
            .child(
                div()
                    .id("launcher-button")
                    .cursor_pointer()
                    .rounded_md()
                    .px_4()
                    .py_2()
                    .bg(rgb(0x264f83))
                    .on_click(cx.listener(|view, _, _, cx| {
                        view.pressed = true;
                        cx.notify();
                    }))
                    .child(if self.pressed { "Ready" } else { "Start" }),
            )
    }
}

pub fn run(smoke: bool) -> Result<(), String> {
    #[cfg(not(target_os = "linux"))]
    if smoke {
        return Err(
            "GPUI 0.3.0 has no accessible D3D11 presentation notification for this smoke test."
                .into(),
        );
    }

    let result = Rc::new(RefCell::new(None));
    let launch_result = Rc::clone(&result);
    gpui_platform::application()
        .with_quit_mode(gpui::QuitMode::LastWindowClosed)
        .run(move |cx: &mut App| {
            let bounds = Bounds::centered(None, size(px(420.), px(260.)), cx);
            let smoke_result = Rc::clone(&launch_result);
            let window = cx.open_window(
                WindowOptions {
                    window_bounds: Some(WindowBounds::Windowed(bounds)),
                    ..Default::default()
                },
                move |window, cx| {
                    window.set_window_title("FlatOut 2 Recomp Launcher");
                    if smoke {
                        start_smoke(window, cx, smoke_result);
                    }
                    cx.new(|_| Launcher {
                        pressed: false,
                        smoke,
                    })
                },
            );
            cx.spawn(async move |cx| {
                if let Err(error) = window.await {
                    *launch_result.borrow_mut() = Some(Err(error.to_string()));
                    cx.update(|cx| cx.quit());
                }
            })
            .detach();
            cx.activate(true);
        });
    let result = result.borrow_mut().take();
    match result {
        Some(result) => result,
        None if smoke => Err("GPUI exited without reporting a presented frame.".into()),
        None => Ok(()),
    }
}

#[cfg(target_os = "linux")]
fn start_smoke(window: &mut Window, cx: &mut App, result: Rc<RefCell<Option<Result<(), String>>>>) {
    use std::time::{Duration, Instant};

    let observer = presentation::Observer::new(window);
    // Keep the platform handles alive until the observer is dropped.
    window.on_window_should_close(cx, |_, _| false);
    let window = window.window_handle();
    let executor = cx.background_executor().clone();
    cx.spawn(async move |cx| {
        let checked = async {
            let mut observer = observer?;
            let deadline = Instant::now() + Duration::from_secs(15);
            let mut next_redraw = Instant::now();
            loop {
                if let Some(backend) = observer.presented()? {
                    if let Some(gpu) = window
                        .update(cx, |_, window, _| window.gpu_specs())
                        .map_err(|error| error.to_string())?
                    {
                        println!(
                            "GPUI presented its first frame ({backend}); driver={}; adapter={}",
                            gpu.driver_name, gpu.device_name
                        );
                    } else {
                        println!("GPUI presented its first frame ({backend}).");
                    }
                    break Ok(());
                }
                if Instant::now() >= deadline {
                    break Err("Timed out waiting for compositor presentation feedback.".to_owned());
                }
                if Instant::now() >= next_redraw {
                    window
                        .update(cx, |_, window, _| window.refresh())
                        .map_err(|error| error.to_string())?;
                    next_redraw = Instant::now() + Duration::from_millis(250);
                }
                executor.timer(Duration::from_millis(10)).await;
            }
        }
        .await;
        *result.borrow_mut() = Some(checked);
        cx.update(|cx| cx.quit());
    })
    .detach();
}

#[cfg(not(target_os = "linux"))]
fn start_smoke(_: &mut Window, _: &mut App, _: Rc<RefCell<Option<Result<(), String>>>>) {
    unreachable!("unsupported smoke requests return before GPUI starts")
}
