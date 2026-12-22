# R1c notes (pyjson, py_fmt, expr, cli, fixtures, crate notices, fo2lift.yml)

Done: the four modules; `fixtures/` with `generate.py` (Python on synthetic inputs only; `fmt_read` runs the real
`Lifter._fmt_read` and `lift_patches.fmt` through the project `.venv`, capstone 5.0.7 there, register ids are the same in
5.0.x); `notices.py` and `NOTICES-crates.md` (32 crates, every licence allowed: MIT, Apache-2.0, Zlib, Unicode-3.0 or an
OR choice including them); `tests/notices.rs` (lock and file must agree, licence set); `tests/exit_codes.rs`;
`.github/workflows/fo2lift.yml`; PINNED.md lines.

Decisions
- `cli` gained helpers beyond the frozen signatures (additive): `AddressError`, `address_arg` (a bad address is a usage
  error), `leading_flag`, `take_option`, `exactly_one_flag`. `pyjson::to_string` and `float_repr`, `py_fmt::reg_name`
  are additive too.
- `pyjson` writes non-finite floats as `null` (serde_json decides before the formatter); Python writes `NaN`/`Infinity`.
- serde_json's parser is not correctly rounded for long floats (no `float_roundtrip` feature). Only a concern for tests
  that parse long floats: the fixtures keep full-precision floats in a bit-exact table. If a command ever reads floats
  and must round-trip them, the integrator can enable the feature (a manifest change, no new crate).
- `expr`: no `**`, `%`, `/`, shifts, calls; names are ASCII identifiers; `-literal` where the literal alone exceeds i128
  is an error.
- `int(text, 0)`: ASCII only (Python also accepts Unicode digits/whitespace).

Gaps / for the integrator
- `actionlint` is not installed here: the workflow was only parsed as YAML. Run it before the merge.
- `fo2lift.yml`'s Windows job runs `selftest`, which exits 1 until R1a links Capstone: CI is red on the Windows job until
  R1a merges. The Linux job initialises `external/capstone` when `.gitmodules` lists it.
- `notices.py --check` runs in the Linux job; `NOTICES-capstone.md` is R1a's, not covered.
- When a crate is added or updated: `cargo fetch --locked && python3 tools/fo2lift/notices.py`.
- The generator needs `capstone` for `py_fmt.json`: `.venv/bin/python -I tools/fo2lift/fixtures/generate.py`.
