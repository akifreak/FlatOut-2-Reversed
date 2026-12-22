# R5 — Rust catalog pipeline

- The subcommands are `merge-seeds`, `catalog`, `jump-table-seeds`,
  `prepare-module`, and `reachable-filter`. `catalog` performs one pass; the
  caller controls the outer merge/catalog/table loop and its count-based stop.
- Discovery stores ranges and edges instead of per-function instruction objects.
  Detail and probe use separate VA-keyed caches for whole in-section windows;
  cross-section and data-start windows decode the contiguous raw slice uncached.
  Ownership uses a per-offset array, and interior coverage uses a bitset.
- `catalog --window-trace PATH` writes the frozen JSONL format. The order of
  integer sets matters only in the switch recursion and weak-body probe
  worklists; those reproduce the pinned oracle's CPython 3.14 slot order.
- Locked build, tests (48 passed, two ignored PE image checks), and clippy
  with `-D warnings` passed in a private integration directory against R1a/R1c
  from main and the R1b PE implementation (`3d478aa`). On a synthetic
  PE32 executable and DLL with relocations, an export, switch tables and
  code-pointer seeds, both catalog passes and all five commands matched the
  Python files byte for byte. The synthetic window stream matched all 53
  Python records, including interior walks and dispatch closure.
- A second synthetic sweep matched 64 catalogs and 41,936 trace records
  against Python, including overlapping candidates, weak pointer probes,
  prefixed returns, and empty reads at the interior walk's section boundary.
- R1b dependency: when the synthetic DLL also imports a named function,
  `prepare-module` matches the Python bytes and seeds, but `Image::open`
  rejects its own earlier output on the rewritten import lookup thunk.
  The reopened image returned directly by `relocate_write_reopen` uses the
  lenient parser; the three follow-on commands need to reopen the on-disk
  image across separate processes. The integrator has the reproducer details.
- Both real-image checkpoints await approved heavy slots and frozen-format R0
  window traces. No executable or DLL game catalog was run for these checks.
