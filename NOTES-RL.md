# NOTES-RL: the release layout (drafts for the integrator)

Package RL, branch `wp/release-layout`. Nothing here was run against GitHub; every workflow script was rehearsed against
a fake `gh` (`tools/release/tests/{fake_gh,rehearsal,test_promote_workflow}.py`). `actionlint` is not installed on this
machine: YAML is checked by loading it with PyYAML, and `test_workflows.py` runs `bash -n` on every `run:` body
(`test_every_run_script_parses_as_bash_and_the_yaml_loads`). `shellcheck` is not installed either.

## Files

New: `tools/release/sums_check.sh` (the one SHA256SUMS validator, sourced), `tools/release/release_lib.sh` (API helpers
shared by `release.yml` and `promote.yml`, sourced; fail-closed rules), `tools/release/tests/{test_sums_check,
test_promote_workflow,fake_gh,rehearsal}.py`. Changed: `promote_check.sh`, `gate.sh`, `gate_lib.sh`,
`.github/workflows/{release,promote}.yml`, `tests/{test_promote_check,test_workflows,test_gate_tools}.py`.
`release_lib.sh` was not named in the plan; it is a new file of this package, and it is what keeps the workflow scripts
rehearsable (the same functions run in CI and in the tests).

## Deviations and decisions (please read)

1. **`$TAG` can only be dereferenced after the undraft.** A draft has no Git tag yet (GitHub creates it when the release is
   published). So `publish` checks `target_commitish == $GITHUB_SHA` on the player draft, undrafts, then checks that `$TAG`
   dereferences to `$GITHUB_SHA` (a failure there is red, the release stays as it is). The kit release has the same pair.
2. **The schedule arm no longer needs a nightly candidate.** `publish` used to run on schedule only when the `prune` job found
   a nightly to delete. Kits can be eligible without any nightly, so the condition `candidates != '[]'` is gone: the
   schedule run is a cheap read when there is nothing to delete.
3. **Fail closed means red.** An API error, a malformed page, a tag that cannot be dereferenced, or a published nightly
   whose tag is missing ends the "Remove kit releases…" step red with no deletion, so a broken API is visible. A draft
   nightly (no tag yet) protects its `target_commitish`; if that is not a 40-hex commit the run fails closed.
4. **One pending run per concurrency group.** The shared group `release-write` has `cancel-in-progress: false`, but GitHub
   keeps only one *pending* run per group and cancels older pending ones. Two pushes close together can therefore drop the
   middle push's `publish`. The consequence is "no nightly for that commit" (the close treats it as pending), never a
   half-published state. Noted, not changed.
5. **The kit job installs PyYAML** (`pip install PyYAML==6.0.2`) before `python -m unittest -v`, because the rehearsals read
   the workflow YAML. Without PyYAML the rehearsal tests skip themselves.
6. **`gate.sh` depends on LU's reason string**: `launcher_update_check` demands exactly `update: none (same commit)`
   (the plan's text). If LU words the same-commit reason differently, change `gate_update_check` in `gate_lib.sh`
   (and its test) to match. Under Wine the same check is a GAP step (reported, not blocking).
7. **`promote_check.sh` with the old single-directory layout**: passing one directory twice is exit 2 ("layout 1 cannot be
   promoted"); passing a layout-1 set as the player dir is exit 1 ("unexpected asset in the player dir"). The `RealNightly`
   test (skipped offline) downloads a layout-1 nightly and expects exit 2.
8. **`promote.yml publish` gained a checkout** (it needs `sums_check.sh` and `release_lib.sh`); `persist-credentials: false`.
   The artifacts are now `verified-player` (two files) and `verified-kit-sums` (the one `SHA256SUMS`). `verify` outputs
   `player_count` and `kit_count`, both read from `promote_check.sh`'s last line.
9. The `Remove eligible nightlies` step still uses plain `gh api`/`gh release delete` as before; a failed deletion stops the
   run (bash `-e`) before the kit step. The rehearsal covers it (`test_a_failed_nightly_deletion_stops_before_any_kit`).

## Checkpoint map

| Checkpoint | What | Commit |
|---|---|---|
| 1 | `sums_check.sh`, `promote_check.sh` two sets, tests (negative: layout 1, one tampered copy per rule) | 3a79016 |
| 2 | `release.yml` publish: classify, kit draft → check → publish → public check, player draft → check → publish; rehearsal harness | 1620cbb |
| 3 | pruning of kits (protected set, fail closed, recheck before delete) and its tests | db474f4 |
| 4 | `promote.yml` two jobs; rehearsal of both | 091b753 |
| 5 | `gate.sh`/`gate_lib.sh`: two sets, interpreter identity, `launcher_update_check` | cb4d300 |
| 6 | this file; PyYAML in the kit job; the `bash -n` stand-in for actionlint | (the last commit) |

## Draft for `docs/release.md`

> ### Release layout 2 (from v0.2.0)
>
> | Release | Tag | Kind | Assets |
> |---|---|---|---|
> | player, nightly | `nightly-YYYYMMDD-<12 hex>` | published prerelease | the two launchers |
> | player, stable | `vX.Y.Z` | published release, latest | the same two files, byte-identical |
> | kit | `kit-<full commit>` | published prerelease, never latest | the nine kit files and `SHA256SUMS` (10 assets) |
>
> The kit release's `SHA256SUMS` has 11 lines: the nine kit files and the two launchers. It is the one source of every
> hash (launcher and gate). The player release has no `SHA256SUMS`. One kit release per commit; a nightly and the stable
> promoted from it share it.
>
> **Publication order** (`release.yml`, job `publish`): the state of both tags is classified first (Git tag absent, at the
> commit, or elsewhere; release absent, draft or published; an API error is never read as "absent" and fails the run red).
> Only when both tags and both releases are absent does it create anything: the kit release as a draft with its ten assets
> (`--prerelease --latest=false`), the draft's assets downloaded by id and compared, then published; the published kit read
> back through `releases/tags/kit-<commit>` (published, prerelease, exactly the ten names, `SHA256SUMS` digest, tag at the
> commit); only then the player release as a draft with the two launchers, checked against the kit's `SHA256SUMS`, then
> published. A Git tag at another commit is an error; any other existing state (a draft, an orphan kit, a leftover tag)
> is a warning: nothing is created, rebuilt or paired, and the existing draft or orphan is kept. `publish` and
> `promote.yml`'s `publish` share the concurrency group `release-write`.
>
> **Pruning** (the daily schedule): nightlies older than 14 days first (a failed deletion stops the run). Then every
> `kit-<40 hex>` published prerelease older than 14 days whose tag dereferences to its suffix and whose commit is named by
> no remaining release is deleted with its tag. Protected: every `v*` Git tag (annotated tags followed, with or without a
> release) and every remaining `nightly-*` release. The protected set and each candidate are re-read right before the
> deletion; any API doubt means no kit is deleted. The kits of v0.1.0 (layout 1) are not kit releases and are never touched.
>
> **Promotion** (`promote.yml`): the annotated tag's `sha256sums:` line is the digest of `kit-<commit>/SHA256SUMS`.
> `verify` downloads the nightly's two files and the kit release, requires `kit-<commit>` to be a published prerelease at
> that commit, and runs `promote_check.sh <player> <kit> <nightly> <commit>`. `publish` takes exactly the two launcher
> lines out of the verified `SHA256SUMS`, creates the stable release as a draft with the two files, re-downloads the draft
> by id and checks it, re-reads `kit-<commit>` (published, same digest, tag at the commit), undrafts with
> `make_latest=true` and checks that `releases/latest` is the tag. The kit release is never modified.
>
> **The gate's Python.** `gate.sh` runs the launcher with `GATE_LAUNCHER_PATH` (default `/usr/bin:/bin`; the close sets
> `<repo>/.venv/bin:/usr/bin:/bin`, because the machine's system Python has no capstone or pefile). The report records the
> interpreter the launcher will find (resolved path, version, venv or not, capstone and pefile versions) and, for a venv,
> the line "player prerequisite emulated by a venv". No system packages are installed for the gate. The gate's new
> blocking step `launcher_update_check` runs the verified AppImage with `--check-update --channel nightly --release <tag>`
> and requires exit 0 and exactly `update: none (same commit)`.

## Draft for `AGENTS.md` (hard limits)

Replace "except the CI's 14-day nightly pruning" with:
"except the CI's 14-day pruning of nightlies and of `kit-*` releases no remaining release names (user decision 2026-12-24)".

## Test commands

`FO2_PROMOTE_OFFLINE=1 python3 -m unittest` from the repository root: 214 tests, 3 skipped (the offline real-nightly test, the AppImage build that needs
`FO2_APPIMAGE_TOOLS`, and the dry-run kit test that needs the submodules). Single modules: `python3 -m unittest tools.release.tests.test_promote_workflow`.
