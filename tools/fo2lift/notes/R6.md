# R6 checkpoint 1

H1b runs from the integrator's checkout after the snapshot is verified. Use
the oracle venv and the existing heavy-job lock. The commands to pass to
`heavy.sh`, in order (the final argument is the module selector), are:

```sh
export FO2_ORACLE_REF=/home/lukas/fo2-oracle/ref-r5
export FO2_ORACLE_WORK=/home/lukas/fo2-oracle/work
.venv/bin/python -IB tools/fo2lift/oracle/capture_simd.py exe
.venv/bin/python -IB tools/fo2lift/oracle/capture_simd.py dll
```

Each successful capture publishes its own sorted `addresses` list and
`pins_sha256` under `$FO2_ORACLE_REF/simd-functions/`, after comparing the
instrumented raw lift to the matching checkpoint.

The comparator accepts `<exe|dll> <candidate root>`. A moved record counts
as moved even if its text also changed. Missing and extra counts are
reported on catalog coverage failures; such a tree exits 1. Optional detail
output contains one address and one record-relative line number per row
(line 1 for an absent record or a move with unchanged text). Use a path
under `$FO2_ORACLE_WORK` outside the reference and candidate trees.

# R6 checkpoint 2: lift + writer

`fo2lift lift` is implemented (`tools/fo2lift/src/lift/{mod,flow,operands,arith,misc,fpu,simd_dispatch}.rs`,
`src/writer/mod.rs`). Scalar and x87 handling is a port of `lift32.py`; the lifter state of `LIFTER.md` is the
`Lifter` struct (`flag_state` is a `(setter, operands)` pair like Python's tuple).

Measured against `ref-r5` with `oracle/compare_functions.py` (full-module runs take about 3 s each):

| Module | non-SIMD identical | SIMD | unit frames, funcs.h, dispatch, imports |
|---|---|---|---|
| exe | 16306 / 16306 | 0 / 163 (placeholder) | identical |
| dll (`d3dx_`) | 4723 / 4723 | 0 / 149 (placeholder) | identical |

* `lift_stats.json` differs only through the SIMD placeholder: `c_lines` (one line per SIMD instruction instead of the
  real emission), and for the DLL `unimplemented_total`/`3dnow` (R7's emission produces the 3DNow! diagnostics).
  `seconds` is wall time and is excluded by the comparator.
* `lift/simd_dispatch.rs` is a stand-in for `simd::handles` (a port of `simd32.ALL`, `AMBIG`, `_CMP_RE`,
  `_is3dnow`), because `simd::handles` is still `todo!()`. R7 switches `Lifter::emit` to `crate::simd::handles` and
  deletes the stand-in. xmm detection uses the Capstone 5.0.7 ids 122..=129.
* Python branches that are unreachable because SIMD dispatch catches the mnemonic first (the MMX tables, `movq`,
  `movd`, `emms`, `movss`) are not ported. Branches Python only reaches through a raised `AttributeError`
  (`fnstenv`/`fldenv` without a memory operand) lift to `RECOMP_UNIMPL` here; neither occurs in the pinned modules.
* `patch_sites`, `reloc`, `func_names` and `precise_sbb` are never set by the writer, so they are not modelled;
  `precise_carry` is always on.
* Clippy (`-D warnings`) and `cargo test --locked` pass; two tests in `lift/mod.rs` lift synthetic bytes.
