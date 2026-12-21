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
(`smoke.sh race`). The round closes when everything is green, docs are synchronised (README, `src/README.md`,
`docs/plan.md`) and what was deferred is written into the next plan.

## Hard limits

- Nothing derived from the game leaves the machine: no `build/gen`, `build/lift`, `assets/`, generated C, the Ghidra
  names, or archives with game content in CI, releases or logs.
- GitHub: the integrator pushes main after a round closes green (fetch first, never force) and promotes stable
  releases as the roadmap says. Never force-push, rewrite history, move or delete tags or releases (except the CI's
  14-day nightly pruning), or change repository settings or secrets.
- Stop and report to the user on: an unresolved mismatch against the lift or a suspected lifter bug; a race-test
  failure that bisecting does not isolate; a plan that leaves the two tracks, removes code or changes the global
  configuration; licensing uncertainty, off-allowlist archive content, failed release verification; a diverged
  remote or CI failing twice on main; 5 rounds in one run, or 3 in a row with nothing a player or the progress
  table would notice; a finished track.
