# R1a — Capstone

- `external/capstone` is pinned to upstream tag `5.0.9` (annotated tag
  `841cee33c3c630cf7d321a64f47aefe7b0b8da99`, commit
  `022575848782a4801fd150fdbc927effcbca0864`). Initialize the submodule
  before building. `cc` builds the seven core and seven x86 translation
  units locally, using Capstone's full, non-diet x86 decoder and printers
  and default allocator. The shim rejects any different Capstone version
  at compile time. No system Capstone or build-script download is used.
- Each Rust decoder owns a native x86-32 Intel-syntax handle with a
  reusable instruction. It sets detail independently by mode, retains the
  native text and raw operand values, and uses the caller's exact input
  length. Decoder creation checks C/Rust `sizeof`, alignment and offsets
  before any flat records cross the shim. `selftest` exercises both modes,
  a segment override, signed displacement and immediate, exhaustion,
  truncation, and a successful decode after a stop.
- `decode-digest` is wired to R1b's frozen `Image`, `FileView` and
  `MappedView` interfaces. It hashes every available prefix for each
  mode and writes LF TSV rows in increasing VA order. `--file-view`
  uses the first matching code section's raw translation; `--mapped`
  uses the RVA. The raw synthetic reader exists only in the unit test.
  Until the R1b implementation is present, use the synthetic tests;
  running `decode-digest` on an image reaches the PE stubs on this branch.
- The synthetic 17-row digest (16 code bytes and a translated offset at
  EOF) matches the wheel installed as Capstone **5.0.9** in the oracle
  venv, including raw registers, signed immediates/displacements, a relative
  call, `repz ret`, and short-window stops. Upstream's Python
  `capstone.__version__` string reports `5.0.7` in that wheel; installed
  distribution metadata says `5.0.9`, and `cs_version()` reports API `5.0`.
- `tools/fo2lift/NOTICES-capstone.md` lists all 14 translation units and
  the 14 generated `.inc` fragments compiled into them, with Capstone
  BSD-3-Clause and the legacy LLVM NCSA notices where applicable. The
  source and fragment lists were checked against `build.rs` and `cc -MM`;
  both quoted license texts were checked against the pinned checkout.
- Linux build, test and clippy passed offline with `--locked`; the
  MinGW compiler also accepted the C sources and shim. The Windows Rust
  target is not installed here, so `fo2lift.exe selftest` remains for CI.
  The all-offset EXE/DLL comparisons in the two views remain for the
  integrator after R1b and the R0 digests, in the round's heavy-job slot.
