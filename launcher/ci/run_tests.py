"""Run the launcher's tests from a folder of built binaries (the Windows test bundle, or a Linux build folder).

    python launcher/ci/run_tests.py <bundle folder> [--fake fake_builder.py] [--log-dir <folder>]

Every test executable runs on its own; its output goes to <log-dir>/<name>.log (default: a new folder in the system
temp directory), is echoed afterwards and, when the test fails, summarised in one line: as a GitHub Actions
`::error title=<test>::...` annotation when running there (the annotations are all that can be read without a token),
as a `FAIL` line elsewhere. The summary holds the last lines of the output without local paths, at most 800 characters.

The interpreter that runs this script is the interpreter the tests give the fake builder (FO2_TEST_PYTHON), so on
Windows the tests use the runner's Python and under Wine the Windows Python started with `wine python.exe`. The exit
code is 0 only if every test passed.
"""
import argparse
import os
import platform
import re
import subprocess
import sys
import tempfile
from pathlib import Path

LIMIT = 800

# An absolute path (either separator, with or without a drive) collapses to its last component.
PATH = re.compile(r"(?:[A-Za-z]:)?[\\/](?:[^\s\"'|\\/]+[\\/])+([^\s\"'|\\/]+)")


def scrub(text):
    return PATH.sub(r"\1", text)


def escape_data(text):
    return text.replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")


def escape_property(text):
    return escape_data(text).replace(":", "%3A").replace(",", "%2C")


def describe_exit(code):
    if code is None:
        return "timed out"
    unsigned = code & 0xFFFFFFFF
    text = f"exit code {code}"
    if code > 255 or code < 0:
        text += f" (0x{unsigned:08X})"
    hints = {0xC0000135: "a DLL was not found", 0xC000013A: "stopped by Ctrl+C/Ctrl+Break",
             0xC0000005: "access violation", 0xC0000409: "fast fail / abort", 0xC0000139: "entry point not found"}
    if unsigned in hints:
        text += f": {hints[unsigned]}"
    return text


def summary(code, log_text):
    lines = [scrub(line.strip()) for line in log_text.splitlines() if line.strip()]
    tail = " | ".join(lines[-8:])
    text = f"{describe_exit(code)}; last output: {tail}" if tail else f"{describe_exit(code)}; no output"
    if len(text) > LIMIT:
        text = text[:200] + " ... " + text[-(LIMIT - 205):]
    return text


class Runner:
    def __init__(self, folder, fake, log_dir):
        self.folder = folder
        self.log_dir = log_dir
        self.suffix = ".exe" if os.name == "nt" or (folder / "runner_test.exe").exists() else ""
        self.env = dict(os.environ, FO2_TEST_PYTHON=sys.executable, FO2_TEST_FAKE=str(fake),
                        SDL_VIDEO_DRIVER="offscreen")
        self.failed = []
        self.on_github = os.environ.get("GITHUB_ACTIONS") == "true"

    def run(self, label, name, args, timeout=180, level="error"):
        """Run one executable; True if it exited with 0. Output is a file, not a pipe: a grandchild that keeps a
        handle open cannot hold the reader."""
        exe = self.folder / (name + self.suffix)
        log = self.log_dir / (label + ".log")
        print(f"::group::{label}" if self.on_github else f"== {label}", flush=True)
        code = None
        with open(log, "wb") as handle:
            try:
                done = subprocess.run([str(exe), *args], env=self.env, timeout=timeout, cwd=self.folder,
                                      stdin=subprocess.DEVNULL, stdout=handle, stderr=subprocess.STDOUT)
                code = done.returncode
            except subprocess.TimeoutExpired:
                code = None
            except OSError as error:
                handle.write(f"cannot start {name}: {error}\n".encode())
                code = -1
        text = log.read_bytes().decode("utf-8", errors="replace")
        sys.stdout.write(text if text.endswith("\n") or not text else text + "\n")
        print(f"[{label}: {describe_exit(code) if code != 0 else 'passed'}]", flush=True)
        if self.on_github:
            print("::endgroup::", flush=True)
        if code == 0:
            return True
        self.failed.append(label)
        message = summary(code, text)
        if self.on_github:
            print(f"::{level} title={escape_property(label)}::{escape_data(message)}", flush=True)
        else:
            print(f"FAIL {label}: {message}", flush=True)
        return False


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("bundle", type=Path)
    parser.add_argument("--fake", type=Path)
    parser.add_argument("--log-dir", type=Path)
    args = parser.parse_args(argv)

    folder = args.bundle.resolve()
    fake = (args.fake or folder / "fake_builder.py").resolve()
    log_dir = (args.log_dir or Path(tempfile.mkdtemp(prefix="fo2-launcher-logs-"))).resolve()
    log_dir.mkdir(parents=True, exist_ok=True)

    print(f"python {platform.python_version()} ({platform.system()} {platform.release()}), bundle {folder.name}, "
          f"fake builder {'present' if fake.is_file() else 'MISSING'}")
    for entry in sorted(folder.iterdir()):
        print(f"  {entry.name} {entry.stat().st_size if entry.is_file() else '<dir>'}")
    runner = Runner(folder, fake, log_dir)
    if not fake.is_file():
        print(f"::error title=bundle::fake_builder.py is missing from the bundle" if runner.on_github
              else "FAIL: fake_builder.py is missing from the bundle")
        return 1

    for name in ("progress_test", "host_test", "runner_test"):
        runner.run(name, name, [])

    # The window, a few frames, no display; --report because the Windows exe has no console. SDL has two display-less
    # drivers: the first that works is enough, and the log says which one that was.
    with tempfile.TemporaryDirectory() as scratch:
        report = Path(scratch) / "report.txt"
        home = Path(scratch) / "home"
        home.mkdir()
        runner.env.update(HOME=str(home), USERPROFILE=str(home), APPDATA=str(home / "appdata"),
                          LOCALAPPDATA=str(home / "local"), XDG_CONFIG_HOME=str(home / "config"),
                          XDG_DATA_HOME=str(home / "data"))
        window_ok = False
        for driver in ("offscreen", "dummy"):
            report.unlink(missing_ok=True)
            runner.env["SDL_VIDEO_DRIVER"] = driver
            label = f"window-{driver}"
            ok = runner.run(label, "fo2_launcher",
                            ["--frames", "5", "--driver", driver, "--dry-run", "--autostart", "build",
                             "--builder", str(fake), "--python", sys.executable, "--report", str(report)], 60,
                            level="warning" if driver == "offscreen" else "error")
            text = report.read_text(errors="replace") if report.exists() else ""
            print(f"window report ({driver}):", text.strip() or "(none)", flush=True)
            if runner.on_github and not ok:  # annotations are what can be read without a token
                print(f"::warning title=report {driver}::{escape_data(text.strip() or '(none)')}", flush=True)
            if ok and not text.startswith("state=done outcome=1 exit=0"):
                runner.failed.append(label)
                ok = False
                message = f"the window exited 0 but its report was: {text.strip() or '(none)'}"
                print((f"::error title={label}::{escape_data(message)}" if runner.on_github else f"FAIL {label}: {message}"),
                      flush=True)
            if ok:
                window_ok = True
                break
        if window_ok:  # one working driver is a pass; the other's failure is only a note
            runner.failed = [name for name in runner.failed if not name.startswith("window-")]
            print("(window smoke passed)", flush=True)

    print(f"logs: {log_dir}", flush=True)
    if runner.failed:
        print("FAILED:", ", ".join(runner.failed), flush=True)
        return 1
    print("all launcher tests passed", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
