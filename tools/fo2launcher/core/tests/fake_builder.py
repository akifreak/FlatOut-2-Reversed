"""A stand-in for tools/release/fo2build.py: speaks the same line protocol, no game, no tools.

The scenario comes from the environment (FO2_FAKE_SCENARIO) so the launcher's own argument list stays the real one:
  ok        validate, lift, compile, archive, install, done; exit 0           (default)
  fail      validate, then `failed`; exit 1
  crash     two lines, then exit 3 without `failed`
  noisy     garbage lines between progress lines, CRLF, a last line without newline; exit 0
  slow      like ok but waits for a stop request in `lift`; the stop file, SIGTERM or Ctrl+C -> `failed ... interrupted`,
            exit 130
  polite    like slow, but ignores signals: only the stop file works (as on Windows, where there is no SIGTERM)
  stubborn  ignores every stop request, the stop file included (the launcher must kill it)
  tree      like stubborn, plus a grandchild in the builder's own process group/session, its pid written to the file
            named by FO2_FAKE_GRANDCHILD (a forced kill of the tree must end it)
  orphan    like tree, but the grandchild is detached (a new session on Linux, a detached process on Windows) and keeps
            the stdout pipe open, as fo2build.py's tools do (docs/launcher.md, "Cancellation")
  stages    like ok, with a 'wait' of FO2_FAKE_STEP_MS between lines (default 0)
`--stop-file <path>` is the builder's real option (docs/launcher.md): if the file exists when the builder starts it
stops at once with exit 130; otherwise it is polled in every step and wait, and its appearance is a stop request.
The fake never deletes it. FO2_FAKE_ARGS, if set, is a file that receives the arguments (one per line, UTF-8).
Run: python -I fake_builder.py <the builder's arguments>
"""
import os
import signal
import subprocess
import sys
import time

scenario = os.environ.get("FO2_FAKE_SCENARIO", "ok")
step = int(os.environ.get("FO2_FAKE_STEP_MS", "0")) / 1000.0
args = sys.argv[1:]
stop_file = args[args.index("--stop-file") + 1] if "--stop-file" in args[:-1] else None


def stop_requested():
    return scenario not in ("stubborn", "tree", "orphan") and stop_file is not None and os.path.exists(stop_file)


def out(text, end="\n"):
    sys.stdout.write(text + end)
    sys.stdout.flush()


def line(stage, percent, message):
    out(f"[fo2build] {stage} {'-' if percent is None else percent} {message}")
    if step:
        time.sleep(step)
    if stage != "failed" and stop_requested():
        raise KeyboardInterrupt


def interrupted(*_):
    raise KeyboardInterrupt


if os.environ.get("FO2_FAKE_ARGS"):
    with open(os.environ["FO2_FAKE_ARGS"], "w", encoding="utf-8", newline="\n") as handle:
        handle.write("\n".join(args) + "\n")

if scenario in ("stubborn", "polite", "tree", "orphan"):
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    if hasattr(signal, "SIGBREAK"):
        signal.signal(signal.SIGBREAK, signal.SIG_IGN)
else:
    signal.signal(signal.SIGTERM, interrupted)
    if hasattr(signal, "SIGBREAK"):
        signal.signal(signal.SIGBREAK, interrupted)


def spawn_grandchild(detached):
    code = "import time; time.sleep(120)"
    kwargs = {}
    if detached:
        if os.name == "nt":
            kwargs["creationflags"] = 0x00000008 | 0x00000200  # DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP
        else:
            kwargs["start_new_session"] = True
    else:
        kwargs["stdout"] = subprocess.DEVNULL
    child = subprocess.Popen([sys.executable, "-I", "-c", code], stdin=subprocess.DEVNULL, **kwargs)
    with open(os.environ["FO2_FAKE_GRANDCHILD"], "w", encoding="utf-8") as handle:
        handle.write(str(child.pid))


def main():
    if stop_requested():  # present before the start: the launcher's request must not be lost
        raise KeyboardInterrupt
    if "--dry-run" in args:
        for stage in ("validate", "lift", "compile", "archive", "install"):
            line("plan", None, f"{stage}: reads game, writes work")
        return 0
    line("validate", 0, "checking the game folder")
    if scenario == "fail":
        line("failed", None, "FlatOut2.exe is not version 2.1.0.9")
        return 1
    if scenario == "crash":
        line("validate", 50, "halfway")
        return 3
    line("validate", 100, "FlatOut2.exe 2.1.0.9, 1 archive(s), d3dx9_30.dll present")
    if "--check-game" in args:
        return 0
    if scenario == "noisy":
        out("some tool noise")
        out("[fo2build] lift 10 lifting\r", end="\n")
        out("[fo2build] lift 50 half way", end="\r\n")
        out("[fo2build] lift - lifting (running, 30 s)")
        out("[fo2build] lift banana not a percent")
        out("[fo2build] done 100 finished", end="")
        return 0
    if scenario in ("slow", "polite", "stubborn", "tree", "orphan"):
        if scenario in ("tree", "orphan"):
            spawn_grandchild(scenario == "orphan")
        line("lift", 10, "lifting")
        while True:
            time.sleep(0.05)
            if stop_requested():
                raise KeyboardInterrupt
    line("lift", 0, "lifting")
    line("lift", None, "lifting (running, 30 s)")
    line("lift", 100, "lift complete")
    for stage in ("compile", "archive", "install"):
        line(stage, 0, f"{stage} started")
        line(stage, 100, f"{stage} complete")
    line("done", 100, "finished in 1 s; run fo2.x86_64")
    return 0


try:
    code = main()
except KeyboardInterrupt:
    out("[fo2build] failed - interrupted; run again to resume")
    code = 130
sys.exit(code)
