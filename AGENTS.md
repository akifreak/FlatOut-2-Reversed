# Working on FlatOut2Recomp with agents

Read `docs/plan.md` (decisions, status) and the current round plan in `~/.opencode/plan/` first.
The overall roadmap is `~/.opencode/plan/roadmap.md`: track 1 (readable physics up to the world step
`0x0056C850`) and track 2 (automatic releases with a launcher). The user is the architect and is not in the loop;
the loop below runs by itself and stops for the user only on its stop conditions.

## The loop

1. **Plan** with Opus: the `planner` subagent writes `~/.opencode/plan/<date>-round-<n>.md`.
2. **Review** with Astra (`@astra`, GPT-6.3 Astra, read-only). The planner works the findings in.
3. **Implement** in parallel: Sonnet (the integrator, `build`), `@sol` (GPT-6.2 Sol), `@general` (Sonnet) and
   `@local` (Qwen, mechanical tasks with an exact spec only).
4. **Integrate and close** the round, then back to 1, until the track is done.

## Rules for work packages

- One package per agent, one git worktree and branch (`wp/<name>`), created by the integrator. Check
  `git branch --show-current` before editing; never edit outside your worktree.
- Worktrees get read-only symlinks `build/gen` and `build/lift` to the main checkout (`check.py` reads
  `build/lift/FlatOut2.exe`); the rest of `build/` is private. Never copy `build/gen`. Never run `lift.sh` or the
  game build in a worktree. `external/flatout2-portmaster` is initialised at its pinned commit.
- A package owns its new files (`src/<subsystem>/<x>.c/.h`, `tools/recomp/<x>_guest.c`,
  `tests/math/compare_<x>.inc`). An existing file belongs to one package per round. Registries
  (`readable_targets.sh`, `compare.c`, `tests/adapters/link.c`, `check.py`): minimal appends only. Helpers in
  `.inc` files carry a package prefix (`lcp_`, `mesh_`).
- Do not change stubs of lifted functions in `tests/math/compare.c`: ask the integrator.
- Do not touch counts, tables or the progress block in `README.md` and `src/README.md`. Put prose for
  `src/README.md` into `NOTES.md` in the branch; the integrator moves it.
- Done for a readable-source package: `cmake --preset default && cmake --build --preset default && ctest --preset default`,
  `python3 tests/math/check.py --lift` and `python3 tests/math/check.py --lift --sanitize` pass. One commit per function or
  coherent group, in the house style ("Reconstruct ...").
- A mismatch that looks like a lifter bug (like pcrecomp patches 0017/0018): stop and report. The fix is its own
  package and a pcrecomp patch is the user's call.
- A package that fails its checks three times is parked in the round's plan, not retried.
- `@local` gets table rows, counts, stale doc lines and small drafts from a full spec. Never workflow policy,
  configuration, numerical interpretation or adapters. The integrator checks every result.

## Integration (the integrator, main checkout)

Merge one branch at a time. After every merge run ctest, `check.py --lift` and `check.py --lift --sanitize`. After the
last merge of a round: the game build, `check.py --lift --linked build/fo2.x86_64`, `smoke.sh linux`, the race test
(`smoke.sh race`). When a release is wanted, the integrator may dispatch `release.yml` with a version (drafts only) and run
`tools/release/gate.sh X.Y.Z` against the drafts. The round closes when everything is green, docs are synchronised (README, `src/README.md`,
`docs/plan.md`) and what was deferred is written into the next plan.

## Red CI and the GitHub API

- Red CI on main is a priority package for the integrator, ahead of everything else in the round: read the log, fix
  the pipeline, push the fix. Stop and report only after 3 failed fix attempts for the same failure, or when the fix
  needs repository settings or secrets. A failing check is never "fixed" by deleting or weakening it without saying so.
- The GitHub API token (a fine-grained, read-only PAT for this repository) lives in `~/.config/fo2recomp/github-token`
  (mode 600). Send it only as an `Authorization` header to `api.github.com`; never print, log, commit or pass it to
  another service. Without the file, use the anonymous API sparingly (60 requests per hour).

## Hard limits

- Nothing derived from the game leaves the machine: no `build/gen`, `build/lift`, `assets/`, generated C, the Ghidra
  names, or archives with game content in CI, releases or logs.
- No nightlies. CI builds and tests every push and publishes nothing. A release is `vX.Y.Z`, created only by a
  `workflow_dispatch` of `release.yml` (input `version`, main's head) as two **drafts**: the player release `vX.Y.Z` (the
  two launchers) and the kit release `kit-<commit>`. The loop may dispatch it and run the gate against the drafts (read from
  the dispatch run's artifacts with the read-only token), but never signs, undrafts, publishes or promotes a release,
  never runs `tools/release/publish.sh`, and never deletes or moves a release or tag (unless the user explicitly asks for
  that deletion). The user signs `SHA256SUMS` (minisign, a key only the user holds, public key `tools/release/minisign.pub`)
  and runs `publish.sh`.
- GitHub: the integrator pushes main after a round closes green (fetch first, never force). Never force-push, rewrite
  history, or change repository settings or secrets.
- Stop and report to the user on: an unresolved mismatch against the lift or a suspected lifter bug; a race-test
  failure that bisecting does not isolate; a plan that leaves the two tracks, removes code or changes the global
  configuration; licensing uncertainty, off-allowlist archive content, failed release verification; a diverged
  remote; 5 rounds in one run, or 3 in a row with nothing a player or the progress
  table would notice; a finished track.
