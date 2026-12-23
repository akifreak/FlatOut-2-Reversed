# L0: GPUI needs a newer compiler

The application pins GPUI 0.3.0 on the spike branch. Both audited target trees
pass the widened crate allowlist. The workspace check on Rust 1.99.1 stops at
GPUI's use of `str::trim_prefix`, stabilized in Rust 1.100.0. See
`tools/fo2launcher/SPIKE.md` for the check results, native licence findings,
and what still needs verification. L0 awaits a toolchain decision before
implementation; L3 and release artifacts cannot use the spike yet.
