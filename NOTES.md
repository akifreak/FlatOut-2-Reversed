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

## Round 3: developer lift-only mode

Run `python3 tools/release/fo2build.py --game <folder> --work <dir> --stop-after lift`
from an unpacked kit to validate the input and perform the lift without compiling,
building the archive or installing. The launcher should use the full build.
Lift-only mode works with a `make_kit.py --dry-run` source-only kit and needs Python
with capstone and pefile. It rejects `--out`, `--dry-run` and `--check-game`.
`--work` still defaults to `<kit>/work`; its resolved path must not overlap the
game folder. The `done` line says that the archive stage was not validated.
The usual lift key, completion record and step markers let a retry resume and
let a later full build with the same lift inputs reuse the completed lift.
The lift key now covers the scheduler, step mapping and order, output layout
and completeness check. Updating to this key causes one fresh lift per work folder.

## Round 3: cached DLL catalog

The builder and `tools/recomp/lift.sh` use the cached catalog after relocating the
DLL. It runs pcrecomp's existing discovery passes and Portmaster's reachable
filter, with decoded instruction data shared across passes. Kits ship
`tools/recomp/dll_catalog.py`; the builder hashes its contents and the algorithm
name in the lift key.

`FO2_DLL_CATALOG=full tools/recomp/lift.sh` selects the original passes as an
oracle. The script prints the route, and switching routes clears the previous
DLL catalogs, merged and jump-table seeds and completion markers. It keeps the
relocated DLL and its relocation seeds, refreshes the generated DLL units and
reapplies the local x87 window. `build/lift_d3dx/catalog.mode` records the route
after a successful DLL lift.
