# Python lift oracle (developer only)

Run with the main checkout's `.venv/bin/python -IB`. The defaults use
the main checkout and its `assets/FlatOut2`; `--main`, `--game` and
`--ref` override those paths where applicable. Keep the game read-only
and all generated files under `/tmp/opencode`.

Run the jobs in order, waiting for each to finish. `heavy.sh` takes a job
name, a `timeout` duration, minimum available RAM and minimum free disk
in GiB, then the command. It locks the heavy-job slot, samples group RSS
and writes the result to `/tmp/opencode/r4-work/<name>.metrics`.

| Job | Limit | Command (after Python) | Output under `/tmp/opencode/ref-r4` |
|---|---|---|---|
| H1 | 60m | `snapshot.py` | Per-step checkpoints, `pins.json`, final `gen` and `include` |
| H2 | 15m | `pe_experiment.py` | `pe-experiment/*.json`: original and prepared metadata, relocation inventory and changed bytes |
| H3 | 90m | `decode_digest.py`, then `truncation.py` under the same timeout | `decode-digest/*.tsv` and `truncation/*.tsv` |
| H4 | 45m | `window_trace.py` | `window-trace/*.jsonl` |
| H5 | 90m | `capstone_versions.py` | `capstone-versions/`: per-wheel digests, native library pins and differing-offset counts |

Use at least 20 GiB available RAM for H1. The default H1 route uses the
cached DLL catalog. It runs the builder's existing lift steps against a
temporary copy of Portmaster's scripts and config and the main checkout's
patched pcrecomp tools. It also checks the final outputs against round 3's
manifests. The two original stats files in `build/gen` must still match
round 3's raw hashes to permit the `"seconds"` comparison. To repeat that
verification without replaying the lift, run `snapshot.py --verify-only`.
If round 3 was built with `lift.sh`'s name comments, verification replays
that developer-only step on a temporary copy and pins the script and
local Ghidra export in `round3-names.json`. The builder snapshot keeps
its raw bytes.

Catalog, merge and jump-table output directories are named
`{exe,dll}-<step>.pass<n>`. The last merge that observes a repeated seed
count is included even when it does not start another catalog pass.
`lw-analyze/passes.json` records each pass, starting at zero. Its digest
is SHA-256 of the live delta object in sorted-key compact ASCII JSON,
without a trailing newline. Decode, truncation and window order follow
[`../INTERFACES.md`](../INTERFACES.md); the truncation-only TSV drops the
digest field from the decode TSV. To replay only selected window traces
without overwriting an earlier run, repeat `--checkpoint <pass>` and
provide a fresh `--output` directory. `--digest-only` reports the same
JSONL SHA-256 and window count without saving a second trace.

Compare a candidate tree with `compare.sh <subcommand> [candidate]`.
The default candidate is `/tmp/opencode/r4-work/candidate`. It must have
the reference `pins.json` and the same output layout for the selected
step. An exact checkpoint name checks one pass;
`catalog`, `merge-seeds` and `jump-table-seeds` check all published passes.
`final` checks `gen` and `include`. The command exits 0 on identity,
1 on differences and 2 when it cannot verify the pins or the checkpoint.
It checks the reference against the current Python inputs before reading
candidate output; unrelated commits can land on main without invalidating
the snapshot. Set `FO2_ORACLE_MAIN` for a different main checkout.

Equality is byte-for-byte, except that `catalog_reachable.json` compares
as JSON with array order, and only the value of `"seconds"` is ignored
in each lift stats file. Opt in to `--wine-python` only for Windows Python
outputs: it also normalises CRLF in the indented vtable, RTTI and DLL
relocation seeds, the stats, the lift-patches and lw headers, and numbered
C units in the lw strip/apply and final gen checkpoints. Keep the raw
files and any differing lines on the machine.
