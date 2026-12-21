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

## Round 3, P1: the LCP solver (0x00574A50)

- `fo2_lcp_solve` in `src/physics/lcp.c` reproduces the solver bit for bit. It matched
  the lift on 40000 memory-only systems, and the harness runs 10000 per check. About 95%
  solve, 3% give up (the failure path zeroes x and w and returns 0).
- Interface (cdecl, `ret 0x2c`): object (world+0x870), n, nub, A, x, b, w, lo, hi,
  findex, work block. Work block (0x248 bytes, n <= 8): L 0x000, d 0x100, q 0x120,
  out 0x140, dell 0x160, ell 0x180, permutation 0x1a0, c 0x1c0, copy 0x1e0, scratch
  0x200/0x220, state bytes 0x240.
- Path A (nub >= n): factor, solve, x[0..7] = b[0..7], w[0..7] = 0, return 1. Path B
  runs the pivot loop with at most 2n+1 steps per row, so it has no unbounded loop.
- The object's 0x28 holds the caller's findex and 0x54 the permutation. The names
  `FO2_LCP_P` and `FO2_LCP_FINDEX` are swapped relative to that. The values stay,
  because `lcp_guest.c` reads 0x28. Fields 0x2c and 0x3c point to the same array.
  A friction loop reads out[-1] for rows with findex = -1 after a friction row.
- Stack: the solver alone needs 260 bytes below its entry esp, and 1912 bytes inside
  `compare_joint`. `STACK_BELOW` is now 2176. The solver is NFS_LW, so the x87 stack
  leaves no residue.
- The jump table at 0x00575404 (6 entries) is not loaded by the harness. `lcps_tables()`
  seeds it, and `compare_joint` calls it too.
- Harness: `check.py` inserts `observe_lcp_solver(esp)` into the extracted solver.
  `compare.c` logs the argument words. `check_adapter` has a second compared region
  and an ignore range. `compare_joint` uses well-formed systems and compares the
  argument logs of both runs. It ignores five dead words of the joint's frame that the
  lifted callees leave and the C versions do not.
- Systems whose answer is NaN are replaced in the fixture builder. Two NaNs of
  different signs make a result's sign depend on the operand order the compiler picks.
