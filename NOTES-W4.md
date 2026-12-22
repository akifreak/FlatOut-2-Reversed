# NOTES-W4: the builder (cancel, gamedata, supervisor)

For L3 and for `docs/release.md` / `docs/launcher.md` (the integrator moves the prose).

## Cancel: `--stop-file <path>`

- The launcher picks a unique path per invocation (`<work>/state/stop-<pid>-<time>`), makes sure it does not exist, and
  starts `fo2build.py ... --stop-file <path>`. To cancel it creates the file (an empty file is enough).
- The builder never deletes the file. If it exists at start the builder stops at once (before any stage, before the
  work folder is touched): `[fo2build] failed - interrupted; run again to resume`, exit **130**.
- While a tool runs, the builder looks at the stop file every 0.25 s (a reader thread drains the tool's output, so a
  silent tool or a half-written line does not block this). Between steps (validation per archive, lift steps, stages,
  archive stage, each install file, each `gamedata` file) it looks too. A stop ends the tool and everything it started
  (`stop_tree`: SIGTERM to the process group, SIGKILL after 10 s; a Job Object on Windows), then the same exit 130.
- Completed lift steps stay done: the next run (with a **new** stop path) resumes. A stop file left at the old path
  would stop the retry at once, so choose a new path per start.
- The launcher's protocol: write the file, wait 20 s, then kill the builder. SIGTERM to the builder takes the same path
  as the stop file (the builder turns it into an interrupt).

## Playing: how the launcher starts the game

After a successful build `<out>` holds the executable (`fo2.x86_64`, or `FlatOut2.exe` on Windows; the name is
`executable` in `<out>/fo2build-install.json`), `lib/` (Linux) or the DLLs beside it (Windows), `fo2recomp/fo2recomp.bfs`
and `gamedata/`.

- **Executable:** `<out>/<executable from fo2build-install.json>`.
- **Working directory:** `<out>`. The runtime's `findGamePath` takes the local `gamedata` folder (the one holding
  `FlatOut2.exe`) when it gets no argument; the saves go to `<out>/gamedata/Savegame`, which belongs to this install.
- **Arguments:** none. (An argument that is not a flag would be taken as the game folder. Flags the runtime knows
  are `--windowed`, `--cap30/--cap60/--cap=N`, `--lang=xx`; the launcher may add these, never a path.)
- **Environment:** inherit the launcher's. No `LD_LIBRARY_PATH` is needed on Linux (the executable's RPATH is
  `$ORIGIN/lib`). Optional: `FO2_UPDATE_AVAILABLE=<tag>` (shown in the game for a few seconds), `FO2_RENDER=WxH`,
  `NFSU2_LANG`. Do not set `FO2_NO_SUPERVISOR` for the game (builder only).
- Not verified against a real build in this package (no game build was run): the check is that
  `<out>/gamedata/<FlatOut2.exe, any case>` exists, which is what `findGamePath("gamedata")` tests.

## `gamedata`

- Built in the install stage by `install_gamedata`, after the executable, libraries and archive: hard links to every game
  file (`os.link`; NTFS on Windows), `Savegame` (any case, any level) left out of the game tree, `<out>/gamedata/Savegame/`
  a real, local folder (a link there is refused).
- Linking impossible (another drive, FAT): copies, with the free space on `<out>` checked first
  (needed + 64 MiB, else a `BuildError` naming both numbers, before any copy). File symlinks in the game folder are
  followed (the link goes to the real file); folder links are followed with run.sh's checks (a link into the output, a
  loop: refused). Old symlinks in `gamedata` are replaced. Existing equal files are kept; a rerun never touches `Savegame/`.
- The game folder is only read (its files gain a hard link; contents and times are unchanged; tests assert this).
- The install key `keys.gamedata` in `fo2build-install.json` is a hash over the relative names and sizes of the game's
  files. The record is written last.
- A hard link shares the data with the game's file: do not write into `gamedata/` files other than `Savegame/`.

## Supervisor (stretch, done, Linux)

Each tool runs as `python -I -B fo2build.py --supervise <tool> ...`. The builder holds the write end of the supervisor's
stdin; EOF (the builder was killed, crashed, lost its terminal) makes the supervisor SIGTERM the process group, then
SIGKILL after 10 s. The tool shares the supervisor's group, so the builder's `stop_tree` still reaches everything.
The exit code and output pass through. `FO2_NO_SUPERVISOR=1` disables it. Not covered: a tool or grandchild that
starts its own session (`setsid`); the supervisor itself being SIGKILLed (the tool then lives on until the builder's
`stop_tree`; on a builder kill the supervisor is reached by the pipe, not by a signal). Windows relies on the Job Object
(`KILL_ON_JOB_CLOSE`). `docs/launcher.md` can drop the "tools may outlive a killed builder" gap on Linux.

## Tests

`python -m unittest discover -s tools/release/tests -t .` (87 tests): `test_cancel.py` (StopFileTests),
`test_install.py` (gamedata on a synthetic game tree), `test_supervisor.py` (builder killed during tool start, during
a silent tool, with a surviving grandchild). `kit_selftest.py` runs `StopFileTests` with the kit's Python (`-I`, the
repo root added to `sys.path` explicitly), so `win-dry-run` exercises the Job Object path natively. Not run here: the
kit self-test itself and Wine. The lift key changed (orchestration source), so a player's cached lift is redone once.
