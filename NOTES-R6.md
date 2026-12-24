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
