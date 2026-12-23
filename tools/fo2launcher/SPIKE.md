# GPUI launcher spike

## Toolchain and build

- `gpui` and `gpui_platform` are pinned to 0.3.0. Linux uses wgpu with both
  Wayland and X11. The Windows build uses native x86-64 MSVC, D3D11 and
  `+crt-static`; GPUI's build calls Windows SDK `fxc.exe` and embeds the resulting
  shader objects.
- Rust 1.99.1 rejected `str::trim_prefix` in `gpui-macros`. That API stabilized
  in [Rust 1.100.0](https://raw.githubusercontent.com/rust-lang/rust/1.100.0/RELEASES.md),
  which is now pinned in `rust-toolchain.toml` and used by CI. The Linux workspace
  builds on it.
- The production `cargo tree -e normal,build,dev` resolution from this Linux
  host uses 475 registry crate versions for Linux and 295 for Windows (498
  distinct). The notices additionally include native build-side dependencies
  from target-filtered metadata, such as Windows `vswhom`: 502 versions total.
  The all-platform lock lists 679 registry crate versions.
- Cold Linux release build: **79 seconds**, **4,848,620 KiB peak aggregate
  RSS** (4.62 GiB), measured in a fresh Cargo target directory with a warm
  crate cache, Rust 1.100.0, six build jobs, `nice`, thin LTO, and 1-second
  sampling. The final executable is **32,412,048 bytes** after an 18-second
  incremental rebuild with the presentation diagnostics.
  The ELF imports system glibc, GCC unwinding, XCB, xkbcommon and OpenSSL;
  this host uses `libssl.so.4` and `libcrypto.so.4`, and the allowlist also
  permits Ubuntu's `.so.3` versions. Linux output is a plain ELF; L4 packages it.
- No local MSVC binary or size is available. The Windows GNU cross-check
  was blocked by the offline cache missing `winapi-x86_64-pc-windows-gnu`.
  A successful GNU debug check would still not verify a D3D11 renderer:
  upstream emits placeholder shaders on a non-Windows host unless provided
  with shaders from a matching native build.

## Dependencies and redistribution

The approved additions to the crate allowlist are ISC, CC0-1.0, and MPL-2.0
for unmodified code. The workspace's selected Linux and Windows trees pass,
including core's ureq, zip and ICU dependencies. `libloading` (ISC),
`option-ext` (MPL-2.0), and `tiny-keccak` (CC0-1.0) are in the Linux tree.
`cbindgen`, `libfuzzer-sys`, and `dwrote` are present only outside the selected
target trees; their lock entries do not cause them to be included in the
notices. `notices.py --check` checks the committed texts and SPDX selections.
Where a crate archive omitted its licence file, the notices include an
upstream copy and identify its source.

- **FreeType:** the `freetype-sys` crate's vendored fallback is offered as
  `FTL OR GPL-2.0-or-later`; this project selects FTL and includes its terms.
  The build probes system FreeType first and compiles the vendored code only
  on fallback.
- **KDE:** `wayland-scanner` reads the LGPL-2.1-or-later `blur.xml` at compile
  time. `nm -C` confirms the ELF contains generated client request stubs and
  event queue dispatch for `org_kde_kwin_blur` and
  `org_kde_kwin_blur_manager`, and their interface/message tables (including
  the names, argument signatures and target-interface information). The raw
  XML is a build input; neither its protocol nor its interface tags were
  found in the ELF. The launcher does not bundle KDE's compositor or a KDE
  runtime library. The notices include the XML's source and licence.
- **Fonts:** the Linux ELF was checked for the complete packaged Fira Mono,
  Inter and Noto Sans font files (OFL), as well as GPUI, fontdb and ttf-parser
  test fonts. None of those font payloads were embedded.
- **MSVC CRT:** the Visual Studio Enterprise/Professional 2022 terms,
  section 5, permit distribution of the object-code form of items on the
  [Distributable List](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution#visual-c-runtime-files)
  as part of developed applications, subject to those terms including the
  applicable downstream protections. The list describes the CRT redistributable
  package, DLLs and merge modules and excludes Debug CRT. I did not find an
  explicit identification of the retail static CRT archives in that list.
  [Microsoft's terms directory](https://visualstudio.microsoft.com/license-terms/)
  links the edition-specific terms. Confirm the licence for the toolset
  actually used in CI and for the static CRT object code in the EXE before
  release; redistribution is still an open item.

## Launcher checks

- The normal entry point uses `gpui_platform::application()` to open a window
  with a label and a button. Headless `--version`, `--licenses`, and
  `--self-check` run without opening a window. `--self-check` reuses core's
  prerequisites and the configured interpreter. `--headless-install` uses
  the real core feed, kit store, downloader, verifier, and process runner; the
  CLI was checked for argument failures without accessing real releases or game
  files.
- The Linux smoke waits for a successful X11 Present completion or verified
  rendered pixels after an X11 Damage event (for software blits). Wayland uses
  the compositor's `wp_presentation_feedback.presented` event. GPUI's next-frame
  callback alone cannot distinguish successful presentation.
- Local X11 (`WAYLAND_DISPLAY` unset) reported a Present completion. The
  locked desktop later timed out on both backends. A separate virtual KWin
  instance reported `wp_presentation_feedback.presented` on RADV. Xvfb with
  software OpenGL llvmpipe reported Damage and showed the expected smoke
  pixel in the framebuffer. Linux CI runs Xvfb with the Vulkan lavapipe ICD
  and checks the adapter's driver name after presentation; lavapipe was
  unavailable on the local host.
- There is no D3D11 presentation acknowledgment accessible via the public GPUI
  window API. The Windows CI job verifies a native build, imports, tests, and
  the `--version` and `--self-check` entry points; it omits `--smoke-window`
  rather than accepting a window creation or a timer as presentation.
- The GPUI `test-support` dev configuration could not resolve offline:
  `gpui_bench_metrics` was absent from the registry cache. Core and the
  application compile and test together without that feature; GPUI test-platform
  view tests remain unverified. `actionlint` was unavailable; workflow YAML and
  build-script Bash syntax were checked locally.
- Linux workspace tests passed (97 tests), Clippy passed with `-D warnings`,
  and `--licenses` matched the checked-in notices byte for byte. Core ran
  under Wine using gnullvm and the llvm-mingw Windows Python (93 passed,
  including the runner tests; two ignored subprocess fixtures).
