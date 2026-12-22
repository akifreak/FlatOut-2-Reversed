"""Run the launcher's tests from a folder of built binaries (the Windows test bundle, or a Linux build folder).

    python launcher/ci/run_tests.py <folder with progress_test, host_test, runner_test, fo2_launcher> [fake_builder.py]

The interpreter that runs this script is the interpreter the tests give the fake builder, so on Windows the tests use
the runner's Python and under Wine the Windows Python started with `wine python.exe run_tests.py ...`. Needs no
build tree: the fake builder comes from the bundle or the argument. Exit code 0 only if every test passed.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    folder = Path(argv[0]).resolve()
    fake = Path(argv[1]).resolve() if len(argv) > 1 else folder / "fake_builder.py"
    suffix = ".exe" if os.name == "nt" or (folder / "runner_test.exe").exists() else ""
    env = dict(os.environ, FO2_TEST_PYTHON=sys.executable, FO2_TEST_FAKE=str(fake), SDL_VIDEO_DRIVER="offscreen")
    failed = []

    def run(name, args, timeout=180):
        exe = folder / (name + suffix)
        print(f"== {name} {' '.join(args)}", flush=True)
        try:
            done = subprocess.run([str(exe), *args], env=env, timeout=timeout, cwd=folder)
            code = done.returncode
        except subprocess.TimeoutExpired:
            print(f"{name}: timed out after {timeout} s", flush=True)
            code = -1
        except OSError as error:
            print(f"{name}: cannot start: {error}", flush=True)
            code = -1
        if code != 0:
            failed.append(name)
        return code

    for name in ("progress_test", "host_test", "runner_test"):
        run(name, [])

    # The window, a few frames, no display; --report because the Windows exe has no console.
    with tempfile.TemporaryDirectory() as scratch:
        report = Path(scratch) / "report.txt"
        home = Path(scratch) / "home"
        home.mkdir()
        env.update(HOME=str(home), USERPROFILE=str(home), APPDATA=str(home / "appdata"),
                   LOCALAPPDATA=str(home / "local"), XDG_CONFIG_HOME=str(home / "config"),
                   XDG_DATA_HOME=str(home / "data"))
        for driver in ("offscreen", "dummy"):  # SDL's two display-less drivers; the first that works is enough
            report.unlink(missing_ok=True)
            code = run("fo2_launcher", ["--frames", "5", "--driver", driver, "--dry-run", "--autostart", "build",
                                        "--builder", str(fake), "--python", sys.executable, "--report", str(report)], 60)
            if code == 0:
                break
            if driver == "offscreen":
                print("offscreen driver failed; trying dummy", flush=True)
                failed.remove("fo2_launcher")
        text = report.read_text() if report.exists() else ""
        print("window report:", text.strip() or "(none)", flush=True)
        if code == 0 and not text.startswith("state=done outcome=1 exit=0"):
            failed.append("fo2_launcher (report)")
    if failed:
        print("FAILED:", ", ".join(failed), flush=True)
        return 1
    print("all launcher tests passed", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
