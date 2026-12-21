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

# Round 3, P2: 0x0056F7D0 (`fo2_mesh_reduce_contacts`)

Reduces a mesh contact list to at most five contacts. Done and bit-exact against the lift
(10,000 cases, `mesh reduce`).

- **Inputs.** EDI = contacts (stride 0x38: position[3] +0, normal[3] +0xc, velocity[3] +0x18,
  local position[3] +0x24, depth +0x30, tag +0x34, as 0x00571080 writes them). Stack, `ret 0xc`:
  destination (+4), limit (+8, unsigned), count (+0xc). Frame: 0x3c bytes + saved ebx, ebp, esi.
  Constants: 0.0 (0x67db6c), 1.0 (0x67db74), epsilon 1e-5 (0x67de60, passed in).
- **Output.** EAX = number of contacts written to the destination (1 to 5). ECX/EDX leave the copy
  loops' last values (the adapter replays them). Flags: `add esp, 0x3c`.
- **Callee.** 0x005B1940 (lifted, through `Fo2MeshPlaneBasis`): ECX = unit direction, ESI and EDX
  receive two unit vectors perpendicular to it. It reads/writes only the caller's frame at
  esp+0x18/0x28/0x34 and 8 bytes below the call.
- **Pass 1** (unrolled by 4, then singly): x += normal.x in an x87 register (never rounded), y and z
  rounded to float each step; the deepest contact (strictly greater depth, first wins, start -1.0).
  If limit < 5, copy the deepest to the destination and return 1.
- **Pass 2**: direction = sum / |sum|, but the deepest contact's normal if |sum|^2 <= epsilon. The
  x component uses the double inverse, y and z the float-rounded one (frame +0x50). Basis p, q from
  the callee. Per contact the p and q products of the position are summed in a slot-dependent order
  (contact 0 and slot 1: y,z,x; slots 2 and 3: x,y,z; slot 4: z,x,y; singles: x,z,y). p is compared
  unrounded against float min/max, q is rounded to float and compared against float min and the
  *unrounded* initial / stored max in an x87 register. Update min only on strictly less, else max
  only on strictly greater. Indices are kept in frame +0x18..0x24.
- **Pass 3**: list = deepest, then each of the four extreme indices not yet in it (max five).
  Copy the contacts to the destination.
- **Frame image the adapter writes** (so the saved stack compares): +0 esi, +4 ebp, +8 ebx, +0xc
  deepest depth (min p when reduced), +0x10 max p, +0x14 min q, +0x18..0x24 extreme indices (when
  limit < 5: +0x1c, +0x20 hold the y and z sums), +0x28 p, +0x34 q then the list over it, +0x50 the
  last float scratch.
- **Not modelled:** a negative or huge count (the lift loops on unsigned compares), a destination
  overlapping the contacts, and NaN normals (NaN operand order is compiler-dependent; the cases
  avoid them).
- **For P3 (stable declarations in mesh.h):** `Fo2MeshContact`, `Fo2MeshPlaneBasis` and
  `fo2_mesh_reduce_contacts` are new and stay. Existing declarations are untouched.
