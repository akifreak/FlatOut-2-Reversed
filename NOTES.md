# Round 2 release kit checks

- The first `release.yml` run failed in dependency staging on both targets. Its logs
  were unavailable. A clean archive populated with exactly the workflow's submodules
  reproduced a missing SPIR-V header under both native and MinGW Clang: DXVK's
  `dxbc-spirv` has its own SPIRV-Headers pin. Both compiler checks passed after
  fetching that pin. The kit's notices now also include its licence.
- SDL's X11 configuration also failed when XTest was absent. The Ubuntu workflow
  now installs `libxtst-dev`. Dependency staging reports missing tools, submodules,
  disk space, Rust target and the required DejaVu notice before the builds.
- Embedded Python under Wine reproduced `pefile` failing to load `ordlookup`.
  The Windows stage now includes its four Python files, and assembly requires them.
- `win-dry-run` uses the same run's verified archive with the portable self-test.
  The self-test passed on Linux and on the Windows tools under Wine with spaces and
  `é` in both paths. The Windows test also disassembles a synthetic buffer and parses
  the bundled `python.exe`. Both platforms verify the builder's rejection of an empty
  folder and a synthetic wrong executable, then build and run C and C++ programs and
  compile the standalone readable sources.
- After the first repairs, Linux CI passed and Windows staging reached a Cargo
  exit 101. The Windows resource script emitted raw `--whole-archive` and a relative
  object filename. Both Ubuntu 24.04 MinGW GCC variants reject the raw option and link
  the repaired resource archive into a synthetic executable. Both variants also
  resolved the static pthread and GCC exception libraries. CI now reports a short
  failure annotation and retains dependency logs for three days.
- Verify the bfstool repair on Ubuntu before applying the workflow self-test commit.
  Native Windows artifact extraction and execution still need CI. Before publication
  is cleared, add `win-dry-run` to `publish`'s dependencies.

# Round 3, package L (launcher)

- `docs/launcher.md` is the design; `launcher/` builds on its own (`cmake -S launcher -B build/launcher`). The parser
  (`fo2/progress.h`) assumes: a line is `[fo2build] <stage> <percent|-> <message>` with a lower-case stage (letters, digits,
  `-`), percent `-` or 0..100, an empty message allowed, LF or CRLF endings, a last line without newline, arbitrary read
  sizes. `failed` and `done` are classified by stage name; a heartbeat is a `-` line ending in `(running, N s)`. A line
  that does not match is `Kind::Other`, never an error. Success is decided by the exit code, not by the lines.
- Gaps found in the builder while writing the design (nothing changed here): (1) Linux tools run in their own session,
  so after a SIGKILL of the builder they survive and no group kill reaches them; (2) only SIGTERM is handled, a Windows
  console control event (SDL's soft stop) is untested and Ctrl+Break would not run the cleanup; (3) SDL3 cannot start a
  child in a new process group on Linux, so the launcher cannot give the builder a group of its own without a wrapper.
- Prose for `src/README.md`: none.
