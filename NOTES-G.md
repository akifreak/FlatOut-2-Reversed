# Package G: the stable gate (notes for the integrator)

## Files
- `tools/release/gate.sh <nightly tag> [game dir]`: the gate (dev only; the kit allowlist names only `fo2build.py` from
  `tools/release/`, so none of these files ships). Helpers: `gate_run.py` (time limit, peak memory, peak disk of the
  given folders, process group killed on the limit, JSON result), `gate_compare.py` (gen/include of two work folders,
  counts on stdout, names in a local file), `gate-crlf.txt` (the CRLF allow-list; EMPTY until T0.6's documented list
  exists: fill it, until then any CRLF difference blocks).
- `tools/release/promote_check.sh <dir> <tag> <full sha>`; test `tests/test_promote_check.py` downloads the real
  nightly `nightly-20261221-75c05ee5169e` into a fresh empty directory under `/tmp/opencode` (200 MB, skipped offline or
  with `FO2_PROMOTE_OFFLINE=1`; `FO2_PROMOTE_ASSETS=<dir>` reuses a download) and tampers with hard-linked copies.
  `tests/test_gate_tools.py` covers the two Python helpers.
- `.github/workflows/promote.yml`; actionlint (the `rhysd/actionlint` container, with shellcheck) is clean.
- `tools/recomp/smoke.sh installed <install dir> [game dir]`: new mode, the others untouched. Working directory is the
  install folder, no arguments, no `FO2_EXE`/`FO2_RUN_DIR`, the game finds `<install>/gamedata` (W4). Only the headless
  display, the key script and the scripted quit are added (the same markers as the linux/win64 modes), plus a check that
  the runtime printed `Game Directory: gamedata` and that the game folder's file list, sizes and times are unchanged.
  Read-only is a *check*, not a mount: hard links share permissions with the game files, so `chmod` is not an option;
  no bind mount (needs privileges). Fails with a plain message when `<install>/gamedata` is missing, so it needs W4.

## Gate steps and what to know before running it
- Order in `gate.sh`'s header. First failing blocking step ends the run; `report.txt` has pass/fail, times, peak
  memory (sum of RSS over the process group and descendants, plus with Wine every process whose environment holds the
  prefix: an upper bound, shared pages counted more than once), lowest MemAvailable, peak disk (allocated bytes of work
  and out, hard links once, sampled every 20 s) and the verified SHA256SUMS digest.
- **`/tmp` here is a tmpfs (31 GB, 15 GB free when I looked), and `/tmp/opencode/gate` is the plan's default.** A Linux
  work folder plus the Wine one will not fit, and tmpfs counts against RAM. The gate refuses to start below
  `GATE_MIN_FREE_GB` (default 60). Run it with `GATE_BASE=<a folder on a real disk>`; the plan's path is only the default.
- The builder's Python: `GATE_PYTHON`, else `python3`, else the `.venv` of this or the main checkout (the system Python
  here has no capstone). Wine uses the kit's `tools/python/python.exe -I`.
- `GATE_SKIP_WINE=1` gives a partial gate (exit 3), for the Linux slot before the 6 h Wine slot.
- The smokes run the repo's `tools/recomp/smoke.sh`/`race.sh` (from the checkout that holds `gate.sh`), so their run
  directories are `<checkout>/build/smoke-*`. `smoke.sh linux/win64/race` run with `FO2_EXE` on the installed exe.
- The race under Wine is a `gap` step (reported, never blocking): `race.sh` passes `FO2_PHYSICS_TRACE=<Unix path>` and
  checks `trace.bin` on the Unix side; I have not seen whether Wine's file layer accepts that path. If it fails, the
  report says GAP; the plan allows that.
- The comparison needs T0.6's spec. I implemented: byte-identical; `lift_stats.json` equal after removing every
  `"seconds"` key; CRLF-only difference only for paths in `gate-crlf.txt`; anything else, or a file in one tree only,
  is unexplained and fails the gate.

## What I ran
- `python -m unittest` in `tools/release/tests` (80 tests, 1 skipped, the real-nightly test included).
- `gate.sh` partially: with `GATE_SKIP_WINE=1 GATE_LINUX_LIMIT=3` against the real nightly: download, sha256sum -c,
  promote_check, check_kit on both archives, both extractions, the sampler and the limit kill passed; the Linux build
  was killed after 3 s by design. NOT run: any build, any smoke, the Wine path, `smoke.sh installed` on a real install
  (only its usage and missing-gamedata failure paths), the comparison on real work folders.
- `promote.yml`: only actionlint; it has never run (it cannot before a `v*` tag exists, and must not).

## promote.yml, decisions
- Tag, ref and the commit are read through the API (`git/ref`, `git/tags`), not from the checkout, because the
  checkout action may turn an annotated tag into a lightweight one. `main` containment uses `git merge-base
  --is-ancestor` on a fetched `main`, as the plan says.
- `verify` has `contents: read` and `actions: read` only; `publish` is the only `contents: write` job. It re-checks the
  digest, refuses when a release (draft or not) for the tag exists, creates the draft with `--verify-tag --draft`,
  downloads the draft's assets through the API (by id; a draft has no tag URL), checks names, digest and
  `sha256sum -c`, then PATCHes `draft=false, prerelease=false`.
- The artifact between the jobs is `verified-assets` (1 day retention): release files only, no game content.
- Not covered by the unit tests: the YAML's shell logic against the real API.

## Gaps
- No Windows PC; `win-dry-run` is only checked as a job conclusion.
- The in-archive checks use `tar`/`unzip` to stdout for four members only, as `publish` does; the structured archive
  inspection of the launcher round is not applied here, `check_kit.py` (run by `gate.sh`) is the archive guard.
- `promote_check.sh` does not run `check_kit.py` (the workflow does not either); `gate.sh` does.
