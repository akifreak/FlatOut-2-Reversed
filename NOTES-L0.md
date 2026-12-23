# L0: GPUI launcher spike

GPUI 0.3.0 builds locally on Rust 1.100.0. The spike includes the application,
headless CLI, embedded crate notices, release build script, and Linux/Windows
workflow. Desktop X11, Xvfb with software GL, and virtual KWin reported a
presented frame. See
`tools/fo2launcher/SPIKE.md` for the cold-build measurements, exact smoke
coverage, the GPUI test-platform cache gap and the open MSVC CRT question.
