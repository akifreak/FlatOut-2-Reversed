# R4b notes (lw: strip, analyze, apply, header)

Done: `fo2lift lw strip|analyze|apply|header` in `src/lw/` (`mod.rs` dispatch and shared helpers, `analyze.rs`,
`annotate.rs`, `tests.rs`), registered as `lw` in `main.rs`. `compare.sh lw-strip|lw-analyze|lw-apply|lw-header`
IDENTICAL against `/tmp/opencode/ref-r4/` (strip from the annotated `lw-apply` units, analyze/apply from
`lw-strip`, header over `lw-apply`; analyze 3 s, 7 passes). Only light jobs.

Decisions
- One subcommand `lw` with the mode as first argument (INTERFACES.md). The analysis takes `<gen-dir> <info.json>`
  exactly as the script; the additive developer option `--pass-digests <passes.json>` writes R0's per-pass record
  (`pass`, `known`, `changed`, SHA-256 of the sorted-key compact delta JSON; `indent=2` text) that
  `compare.sh lw-analyze` needs. Stderr keeps the script's `pass N ...` lines and the final counter dict.
- Every delta-independent fact of a statement (calls, ICALL, ITAIL, goto targets, x87 need/push/pop) is computed once
  in `prepare`; the passes then only walk. Results are the same as the script's per-pass re-parsing.
- Regex classes use `[0-9]` (Python `\d` is Unicode; the lifted C is ASCII). Text I/O follows Python's text mode:
  UTF-8 and universal newlines in, LF out; a non-UTF-8 unit is an error.
- `info.json` is read through serde with `k` optional (default 8, as `r.get('k', 8)`).
- `fixtures/lw/`: synthetic C (cyclic calls, a label merge, duplicate call sites, ICALL guesses, bad tokens,
  `goto outside`) and the outputs portmaster's scripts produced from it (`info.json`, `annotated.c`, `nfs_lw.h`,
  `passes.json`), made by running the scripts through the project `.venv`. Nothing game-derived.

Not done / for the integrator
- Wine-Python (CRLF) differences are only covered by `compare.sh --wine-python`; Rust always writes LF.
- Wiring (`lift.sh`, `fo2build.py`) is not touched: the Python route stays the default.
