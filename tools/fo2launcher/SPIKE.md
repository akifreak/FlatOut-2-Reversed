# GPUI 0.3.0 spike: waiting on the Rust toolchain decision

The workspace now pins `gpui` and `gpui_platform` to 0.3.0 in `app/Cargo.toml`,
with Wayland and X11 enabled, on top of the merged core crate. The launcher
toolchain remains pinned to Rust 1.99.1.

`cargo check --offline --locked --workspace` fails on 1.99.1 with E0658:
`gpui-macros 0.3.0` calls `str::trim_prefix` in
`src/derive_inspector_reflection.rs:169`. The Linux platform crate also calls it
in `src/linux/platform.rs`. The API was stabilized in
[Rust 1.100.0](https://raw.githubusercontent.com/rust-lang/rust/1.100.0/RELEASES.md).
That is the minimum for this error; the full graph has not been built with it.
The failed check took 15 seconds and peaked at 2,350,084 KiB aggregate RSS
with six jobs under `nice`. No successful cold build time or binary size is
available. Implementation is paused pending the integrator's toolchain decision.

The merged core's `ci/wine-test.sh` passed 93 tests with `FO2_TEST_PYTHON`
pointing to the Windows Python bundled with llvm-mingw. Two subprocess
fixtures are ignored when discovered as standalone tests. Without
`FO2_TEST_PYTHON`, runner tests could not start Python under Wine.

## Licence recheck after the allowlist change

With ISC, CC0-1.0 and MPL-2.0 now allowed for unmodified crates, the merged
workspace had no disallowed crate-level expression in the audited GNU Linux
or MSVC Windows dependency trees (`cargo tree --locked -e normal,build,dev`
cross-checked with locked, target-filtered `cargo metadata`). This covers the
core dependencies, including ureq, zip and ICU. The Linux tree uses 475
registry crate versions and Windows 295, with 498 distinct versions across the
two. The lock lists 679 registry crate versions across platforms and features.
`cbindgen`, `libfuzzer-sys` and `dwrote` are absent from both target trees.
The GPUI-specific `test-support` dev configuration is still unaudited.

FTL was selected for the FreeType fallback. For KDE, `wayland-protocols-plasma`
passes `blur.xml` to `wayland-scanner` at compile time. The scanner generates
Rust client proxy types and request dispatch (e.g. blur creation/commit) and
interface metadata such as protocol names, opcodes and signatures. GPUI
references those generated definitions from its Wayland window and client.
The XML is a build input, not a resource the crate embeds or loads at runtime.
Which generated sections survive release linking has not been checked.

Microsoft's [Visual Studio 2022 redistribution list](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution#visual-c-runtime-files)
allows licensed users to redistribute the listed unmodified CRT
redistributables with the application, under the applicable Visual Studio
terms. The list identifies redistributable files and excludes Debug CRT; it
does not identify the static retail archives by name. Permission for the
actual hosted runner's static CRT objects linked into this exe has not been
confirmed. No Windows executable was produced or cleared for redistribution.

## Initial licence inventory (before the allowlist change)

The proposed pins were `gpui = "=0.3.0"` and `gpui_platform = "=0.3.0"` with
both `wayland` and `x11`. Rust and Cargo were 1.99.1. The highest declared
minimum Rust version in the target metadata was 1.95 (`oo7 0.7.3` on Linux).
The inventory did not compile the graph, so this is not a compiler compatibility
result. The audit pins and experimental lock were removed from the workspace
after the stop.

## Licence exceptions

The original crate allowlist was MIT, Apache-2.0, BSD-2-Clause, BSD-3-Clause, Zlib, and
Unicode-3.0. Each `OR` needs one allowed branch, and each `AND` needs all its
terms. Three registry packages in the audited Linux tree have no allowed branch:

| Crate | Licence | Dependency path |
|---|---|---|
| `libloading 0.8.9` | ISC | wgpu/Vulkan, Wayland's `dlib`, and fontconfig's `dlib` |
| `option-ext 0.2.0` | MPL-2.0 | `zed-font-kit` → `dirs` → `dirs-sys` |
| `tiny-keccak 2.0.2` | CC0-1.0 | X11: `zed-xim` → `ahash` → `const-random` → `const-random-macro` |

These were confirmed in the published `LICENSE` or `LICENSE.txt` files. The
audited Windows MSVC tree had no crate-level SPDX exception. Three additional
exceptions were found in the all-platform lock, outside the two audited target
resolutions: `cbindgen 0.28.0` (MPL-2.0, Apple backend build dependency),
`dwrote 0.11.5` (MPL-2.0, Windows implementation of `zed-font-kit`; the
audited Windows renderer uses D3D11 directly), and `libfuzzer-sys 0.4.13`
(`(MIT OR Apache-2.0) AND NCSA`, optional rav1e fuzzing). The cbindgen licence
file and dwrote source header confirm MPL-2.0. The published `libfuzzer-sys`
archive lists NCSA in its manifest and contains the C++ libFuzzer source; its
root licence files only cover the Rust bindings.

### Native code, protocol inputs, fonts and the Windows runtime

- `freetype-sys 0.20.1` includes FreeType C sources under `FTL OR
  GPL-2.0-or-later`. Its build probes system FreeType first and compiles the
  bundled copy as a fallback. The probe's minimum is 24.3.18; this host's
  `pkg-config --modversion freetype2` reports 26.7.20. No link was checked.
- `wayland-protocols-plasma 0.3.12` includes KDE XML under
  LGPL-2.1-or-later alongside the crate-level licence. GPUI uses generated
  bindings for KDE's LGPL-licensed blur protocol. Review what the licence
  requires for those generated bindings before shipping.
- Native sources/artifacts also include Wayland's C log shim, the Windows
  `vswhom-sys` C++ helper, and Windows SDK import libraries. The D3D11 renderer
  embeds shaders built from HLSL using Windows SDK `fxc.exe`. A non-Windows
  release build needs matching `.cso` files from a native build; the
  non-Windows debug fallback emits empty placeholders.
- `cosmic-text 0.19.0` packages Fira Mono, Inter and Noto Sans font files
  under OFL-1.1. Its source does not embed those files in the library. Other
  packaged test fonts include GPUI's generated `GpuiTestColor.ttf`, fontdb's
  public-domain Tuffy and ttf-parser's fixtures. No release font embedding
  was observed in the inspected source; no binary exists to verify.
- The planned Windows route is native MSVC with `+crt-static`; the static CRT
  is subject to Microsoft's Visual Studio licence and Distributable Code
  terms, outside the crate allowlist. Verify the actual runner toolset,
  applicable terms and redistribution permission before release.
  [Microsoft's redistribution guidance](https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files)
  points to the toolset's REDIST list and licence.

## Evidence and limits

`cargo metadata --offline --locked --format-version 1 --filter-platform`
completed for Linux GNU and Windows MSVC. It returned 495 and 334 distinct
registry crate versions respectively (537 combined). The corresponding `cargo
tree --offline --locked --target … -e normal,build,dev` output contained 448
and 269 registry crate versions actually used by the target trees (468
combined). The all-platform lock contained 648 registry crate versions.
Per-crate inventories with SPDX selections and packaged root licence filenames
are in `/tmp/opencode/l0-linux-inventory.tsv` and
`/tmp/opencode/l0-windows-inventory.tsv`; the exact audit inputs are
`/tmp/opencode/l0-audit-app-Cargo.toml` and `/tmp/opencode/l0-audit-Cargo.lock`.

The target inventory includes the existing workspace dev dependencies. A
separate attempt to resolve GPUI's planned `test-support` dev feature offline
failed because the cache lacked `gpui_bench_metrics`. The all-target unfiltered
`cargo metadata` also could not run offline because it lacked
`accesskit_macos`; the additional lock-only SPDX findings above used cached
manifests and published docs.rs manifests. Target licence files were read
where packaged, but some crates lacked root licence files. This is a stop
report, not a complete redistribution clearance or generated notices.

There was no launcher build, so cold build time, peak memory and binary sizes
are unmeasured. Neither Linux backend nor Windows D3D11 was run. Notices, the
test platform, the headless CLI and first-present smoke test, and the workflow
were not implemented after the licence stop. `actionlint` was not on `PATH`.
