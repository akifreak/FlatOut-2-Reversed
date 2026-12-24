# R7: simd32 in Rust

`tools/fo2lift/src/simd/mod.rs` ports `simd32.py` (`handles`, `emit`, every `_emit` branch in Python order).
`lift/simd_dispatch.rs` (the R6 stand-in) is deleted; `Lifter::emit` calls `crate::simd::handles`/`emit`.

Measured against `ref-r5` (candidate-r7, full-module runs, `compare_functions.py`):

| Module | non-SIMD | SIMD | frames, funcs.h, dispatch, imports, lift_stats.json |
|---|---|---|---|
| exe | 16306 / 16306 | 163 / 163 | identical |
| dll | 4723 / 4723 | 149 / 149 | identical (incl. `unimplemented_total`, 3dnow) |

`oracle/compare.sh lift` on the candidate: IDENTICAL (exe 46 files, dll 17 files).

* Python-only crash paths (a vector operand index of a non-vector operand, a memory address of a non-memory
  operand, a missing operand) panic instead of becoming `LIFT FAILED`; none occurs in the pinned modules.
* The Capstone operand union quirk (`op.imm` of a register operand reads the register id) is mirrored in `imm()`.
* No pcrecomp bug or irreproducible Python behaviour found.
* The worktree needed `git submodule update --init external/capstone external/flatout2-portmaster external/pcrecomp`
  for `build.rs`.
