# R4a — `lift-patches`

- `fo2lift lift-patches [--dry-run] <patch-list> <gen-dir> [<header-out>]`, a line-by-line port of
  `tools/recomp/lift_patches.py` in `src/lift_patches/mod.rs`; `// py:` marks pinned behaviour, two lines in `PINNED.md`.
- Regexes use the Rust `regex` crate; Python replacement templates (`\1`, `\g<n>`, escapes) are parsed by hand into a
  `Template`. The real list uses only `\b`, classes, groups and `\1`, all compiled in a test. Known unreproduced corner:
  empty regex matches next to a previous match (no list line can produce one).
- Tests: every `re` line of the real `lift-patches.txt` compiled and its template run; kind counts (15/310/15), header,
  `expand`, parse errors, and synthetic C for `at`/`re`/`add`, error messages, re-run idempotency, the count check.
- Acceptance: the patch list run on a copy of `ref-r4/exe-lift/recomp_*` gave 340 patches / 1224 copies (same
  summary line as the Python in `--dry-run`); `compare.sh lift-patches` IDENTICAL (43 files, header included).
- Gaps: files must be UTF-8 (Python reads with the locale encoding); `str.strip()` vs `trim()` whitespace sets differ
  only for exotic Unicode.
