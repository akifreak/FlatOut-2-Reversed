//! Wait for the window system to acknowledge a submitted frame. GPUI's
//! `on_next_frame` runs before the renderer and cannot prove presentation.

use gpui::Window;
use raw_window_handle::{HasDisplayHandle, HasWindowHandle, RawDisplayHandle, RawWindowHandle};
use wayland_backend::client::{Backend, ObjectId};
use wayland_client::globals::{registry_queue_init, GlobalListContents};
use wayland_client::protocol::{wl_registry, wl_surface::WlSurface};
use wayland_client::{Connection, Dispatch, EventQueue, Proxy, QueueHandle};
use wayland_protocols::wp::presentation_time::client::{wp_presentation, wp_presentation_feedback};
use x11rb::connection::Connection as _;
use x11rb::protocol::damage::{ConnectionExt as _, ReportLevel};
use x11rb::protocol::present::{CompleteKind, CompleteMode, ConnectionExt as _, EventMask};
use x11rb::protocol::xproto::{ConnectionExt as _, ImageFormat, ImageOrder};
use x11rb::protocol::Event;
use x11rb::rust_connection::RustConnection;

pub(super) enum Observer {
    X11 {
        connection: Box<RustConnection>,
        id: u32,
        window: u32,
        root: u32,
    },
    Wayland {
        events: EventQueue<Feedback>,
        feedback: Feedback,
        presentation: wp_presentation::WpPresentation,
        surface: WlSurface,
    },
}

impl Observer {
    pub(super) fn new(window: &Window) -> Result<Self, String> {
        let id = HasWindowHandle::window_handle(window).map_err(|error| error.to_string())?;
        match id.as_raw() {
            RawWindowHandle::Xcb(handle) => Self::x11(handle.window.get()),
            RawWindowHandle::Xlib(handle) => {
                Self::x11(u32::try_from(handle.window).map_err(|error| error.to_string())?)
            }
            RawWindowHandle::Wayland(handle) => {
                let display = window.display_handle().map_err(|error| error.to_string())?;
                let RawDisplayHandle::Wayland(display) = display.as_raw() else {
                    return Err("GPUI did not provide the Wayland display handle.".into());
                };
                // GPUI owns both pointers. The observer uses a separate queue
                // on the same display and is dropped before we quit GPUI.
                let backend =
                    unsafe { Backend::from_foreign_display(display.display.as_ptr().cast()) };
                let connection = Connection::from_backend(backend);
                let surface_id = unsafe {
                    ObjectId::from_ptr(WlSurface::interface(), handle.surface.as_ptr().cast())
                }
                .map_err(|error| error.to_string())?;
                let surface = WlSurface::from_id(&connection, surface_id)
                    .map_err(|error| error.to_string())?;
                let (globals, events) = registry_queue_init::<Feedback>(&connection)
                    .map_err(|error| error.to_string())?;
                let queue = events.handle();
                let presentation = globals
                    .bind::<wp_presentation::WpPresentation, _, _>(&queue, 1..=1, ())
                    .map_err(|error| {
                        format!("The compositor does not provide wp_presentation: {error}")
                    })?;
                presentation.feedback(&surface, &queue, ());
                Ok(Self::Wayland {
                    events,
                    feedback: Feedback::default(),
                    presentation,
                    surface,
                })
            }
            _ => Err("GPUI did not open an X11 or Wayland window.".into()),
        }
    }

    fn x11(window: u32) -> Result<Self, String> {
        let (connection, screen) = x11rb::connect(None).map_err(|error| error.to_string())?;
        let root = connection.setup().roots[screen].root;
        let id = connection
            .generate_id()
            .map_err(|error| error.to_string())?;
        connection
            .present_select_input(id, window, EventMask::COMPLETE_NOTIFY)
            .map_err(|error| error.to_string())?
            .check()
            .map_err(|error| format!("X11 Present event selection failed: {error}"))?;

        // Lavapipe on a server without DRI3 can blit straight into the X11
        // framebuffer without using PresentPixmap. Observe those writes too.
        connection
            .damage_query_version(1, 1)
            .map_err(|error| error.to_string())?
            .reply()
            .map_err(|error| format!("X11 Damage negotiation failed: {error}"))?;
        let damage = connection
            .generate_id()
            .map_err(|error| error.to_string())?;
        connection
            .damage_create(damage, window, ReportLevel::RAW_RECTANGLES)
            .map_err(|error| error.to_string())?
            .check()
            .map_err(|error| format!("X11 Damage event selection failed: {error}"))?;
        Ok(Self::X11 {
            connection: Box::new(connection),
            id,
            window,
            root,
        })
    }

    pub(super) fn presented(&mut self) -> Result<Option<&'static str>, String> {
        match self {
            Self::X11 {
                connection,
                id,
                window,
                root,
            } => {
                while let Some(event) = connection
                    .poll_for_event()
                    .map_err(|error| error.to_string())?
                {
                    match event {
                        Event::PresentCompleteNotify(event)
                            if event.event == *id
                                && event.kind == CompleteKind::PIXMAP
                                && event.mode != CompleteMode::SKIP =>
                        {
                            return Ok(Some("X11 PresentCompleteNotify"));
                        }
                        Event::DamageNotify(event)
                            if event.drawable == *window
                                && smoke_pixel_visible(connection, *window, *root) =>
                        {
                            return Ok(Some("X11 Damage and visible framebuffer pixel"));
                        }
                        _ => (),
                    }
                }
                Ok(None)
            }
            Self::Wayland {
                events,
                feedback,
                presentation,
                surface,
            } => {
                events
                    .dispatch_pending(feedback)
                    .map_err(|error| error.to_string())?;
                // A compositor can discard an update while the window maps or
                // resizes. Wait for a later confirmed update in that case.
                if feedback.discarded {
                    feedback.discarded = false;
                    presentation.feedback(surface, &events.handle(), ());
                }
                Ok(feedback
                    .presented
                    .then_some("Wayland wp_presentation_feedback"))
            }
        }
    }
}

fn smoke_pixel_visible(connection: &RustConnection, window: u32, root: u32) -> bool {
    let check = || -> Option<bool> {
        let position = connection
            .translate_coordinates(window, root, 20, 32)
            .ok()?
            .reply()
            .ok()?;
        let image = connection
            .get_image(
                ImageFormat::Z_PIXMAP,
                root,
                position.dst_x,
                position.dst_y,
                1,
                1,
                u32::MAX,
            )
            .ok()?
            .reply()
            .ok()?;
        let pixel: [u8; 4] = image.data.get(..4)?.try_into().ok()?;
        let rgb = match connection.setup().image_byte_order {
            ImageOrder::LSB_FIRST => u32::from_le_bytes(pixel),
            ImageOrder::MSB_FIRST => u32::from_be_bytes(pixel),
            _ => return None,
        } & 0x00ff_ffff;
        // Match the smoke view itself: map, exposure, decorations and stale
        // contents do not count as a launcher frame.
        Some(rgb == super::SMOKE_COLOR)
    };
    check().unwrap_or(false)
}

impl Drop for Observer {
    fn drop(&mut self) {
        if let Self::Wayland { presentation, .. } = self {
            presentation.destroy();
        }
    }
}

#[derive(Default)]
pub(super) struct Feedback {
    presented: bool,
    discarded: bool,
}

impl Dispatch<wl_registry::WlRegistry, GlobalListContents> for Feedback {
    fn event(
        _: &mut Self,
        _: &wl_registry::WlRegistry,
        _: wl_registry::Event,
        _: &GlobalListContents,
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
    }
}

wayland_client::delegate_noop!(Feedback: ignore wp_presentation::WpPresentation);

impl Dispatch<wp_presentation_feedback::WpPresentationFeedback, ()> for Feedback {
    fn event(
        state: &mut Self,
        _: &wp_presentation_feedback::WpPresentationFeedback,
        event: wp_presentation_feedback::Event,
        _: &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        match event {
            wp_presentation_feedback::Event::Presented { .. } => state.presented = true,
            wp_presentation_feedback::Event::Discarded => state.discarded = true,
            _ => (),
        }
    }
}
