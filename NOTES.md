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

# Round 3, P3: the mesh query top (0x00570040)

## What this package relies on

- **`mesh.h`: nothing.** The query reaches `0x00571080` and `0x0056F7D0` only through the callee ABI (the symbols
  `sub_00571080` and `sub_0056F7D0` with their registers and stack arguments), never through a C declaration. A
  later merge with P2's `mesh.h` therefore needs no change from this package.
- `triangles.h`: `Fo2Triangle` (16 bytes, the record `0x0056D3D0` writes) and `fo2_transform_bounds`, `0x0056D6D0`,
  only as the callee ABI.
- The callees stay symbols, so in the game `--wrap` sends them to the readable versions (`0x0056D6D0`, `0x0056D3D0`,
  `0x00562BB0`, `0x00571080`), and in the tests they are the lifted ones. `0x00562DA0` is **not** called by this
  function (the plan lists it); `0x0056F7D0` is the only callee that is lifted in the game until P2 merges.

## What it does (prose for src/README.md)

`0x00570040` (`fo2_mesh_query`, [mesh_collide.c](physics/mesh_collide.c)) collects the contacts between a rigid box and
a collision mesh. The box's world bounds (`0x0056D6D0`) become a range of cells, which must meet the grid's range on
every axis. A tree of 8-byte nodes covers the cells: an inner node splits one axis (children at the offset in bits 8..
of its first word, relative to the root; the halves at +4 and +6 are the near child's last and the far child's first
cell), a leaf holds a block pair for the triangle unpacker (`0x0056D3D0`), and a node without bit 2 is empty. A leaf is
kept if `0x00562BB0` says its cells touch the box. The kept leaves unpack (at most 256 triangles); each triangle whose
tag is enabled in the caller's table (bit 0 of the byte at +0x0C of 20-byte records) is moved into world units
(int16 x unit) and handed to `0x00571080`, which writes at most one 0x38-byte contact. The loop stops at 32 contacts.
More than three go to `0x0056F7D0`, which picks the ones to keep. The argument slot of the contact pointer is advanced
as the contacts are written. The callees take guest addresses of the intermediate results, so `Fo2MeshQueryFrame` lives
in guest memory.

## Findings

- Callers: only `0x00569F24` in the narrowphase. It overwrites ecx, edx and the flags before reading them, so the
  test masks those three (the same call as `mesh_compare_cpu`). Everything else (registers, x87, saved registers,
  arguments, contact records, the world) matches bit for bit in 10,000 cases (1,500 with contacts, 119 with the
  reduction).
- `0x00562DA0` is not a callee of this function (the plan lists it).
- Transitive lifted functions the cases reach (named in `compare_meshcol.inc`): `0x0056D6D0`, `0x00562BB0`,
  `0x0056D3D0` (with its six unpackers and `0x0040CFD0`/`0x0040CFE0` through the dispatch table), `0x00571080`,
  `0x00570910`, `0x0056F7D0`, `0x005B1940` (called by `0x0056F7D0`), `0x006042B0` (the stack probe).
- The original's 0x1fd4-byte frame is dead on return and is not copied. Three details of it still reach the callees
  and are replayed: the callees run at the stack positions of the original (what they read of their own stale frames
  matches), the fourth words of the first three rows of the reach matrix (never written by the original; the cell
  test reads them), and the buffer for the contacts `0x0056F7D0` keeps (it leaves bytes of the records as they were:
  stale frame bytes, with the block pairs the original stored there).
- Capacities of the original's frame: 46 pending subtrees, 256 leaves, 256 triangles. A corrupt mesh that exceeds them
  overruns the original's frame; here the walk stops adding (leaves) or does not push (subtrees). This is the one
  deliberate difference and cannot occur with the game's meshes.
- The vertex table of the test sits where the wide formats' indices (up to 4 MB past it) stay inside the guest memory.
- Registered in `readable_targets.sh` (`sub_00570040`); `link.c` got stubs for the five callees the adapter names.
  P2 adds `0x0056F7D0` to the targets; the stub then stays harmless.
