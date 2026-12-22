#!/usr/bin/env python3
"""Build the recompiled FlatOut 2 from an unpacked release kit and the player's own game files.

    python3 fo2build.py --game <folder> --out <install dir> [--jobs N] [--work <dir>]
    python3 fo2build.py --dry-run         # the stages and what each reads and writes; no game needed
    python3 fo2build.py --game <folder> --check-game
    python3 fo2build.py --game <folder> [--work <dir>] --stop-after lift   # developer option
    python3 fo2build.py ... --stop-file <path>   # launchers: stop at once (exit 130) when the file exists

Run it from the kit root (tools/release/fo2build.py). It needs no shell, git or patch tool: the kit carries the
Python lifter, CMake, Ninja and the other dependencies (docs/release.md, "Player build"); the Linux kit expects a
system Clang and a Python with capstone and pefile (the interpreter that runs this script).

Stages, each with its own key (a SHA-256 over its inputs) and an atomically written completion record:
  validate  the game folder: FlatOut2.exe 2.1.0.9, d3dx9_30.dll, the archives and the menus the archive script edits
  lift      seeds, catalog, lift and lift patches of the EXE and the DLL, x87 annotations, the two generated headers
  compile   guest objects and the host, linked with the kit's CMake projects
  archive   the game specific fo2recomp/fo2recomp.bfs
  install   exe, libraries and archive into --out, and <out>/gamedata: hard links to the game's files (a copy where
            linking is impossible), its own Savegame/. The installed exe started in <out> finds its data there.
Progress goes to stdout as "[fo2build] <stage> <percent|-> <message>", one line each; everything else goes to the
logs in <work>/logs (and, for a failure, to stderr). Nothing is written into the game folder, and nothing derived from
the game is written outside --work and --out.
"""
import argparse
import hashlib
import inspect
import json
import os
from pathlib import Path
import re
import shutil
import signal
import queue
import subprocess
import sys
import threading
import time

KIT = Path(__file__).resolve().parents[2]
EXE_MD5 = "1f8cae2b47276ca134750ba438aa35ca"
EXE_NAME = "FlatOut2.exe"
DLL_NAME = "d3dx9_30.dll"
DLL_BASE = "0x00A00000"
DLL_CATALOG_ALGORITHM = "cached"
DLL_CATALOG_SCRIPT = "tools/recomp/dll_catalog.py"
ARCH_FLAGS = "-march=x86-64-v2"
OPT = "-O2"
HOST_OPT = ["-O2", "-g", "-DNDEBUG", "-fno-strict-aliasing", "-ffp-contract=off", "-ffunction-sections", ARCH_FLAGS]
STAGES = ("validate", "lift", "compile", "archive", "install")
PREFIX = "[fo2build]"


class BuildError(Exception):
    """A problem the player can act on; the message is shown as it is."""


class Stopped(KeyboardInterrupt):
    """The launcher asked for a stop (the stop file exists). Takes the same path as an interrupt: exit 130."""


STOP_POLL = 0.25   # seconds between looks at the stop file while a tool runs


# ---------------------------------------------------------------------------------------------------------------
# Progress and logs
# ---------------------------------------------------------------------------------------------------------------

class Progress:
    """The launcher's interface: `[fo2build] <stage> <percent|-> <message>`, one line, flushed at once."""

    LINE = re.compile(r"\[fo2build\] ([a-z][a-z0-9-]*) (-|\d{1,3}) (.*)")

    def __init__(self, stream=None):
        self.stream = stream
        self.lock = threading.Lock()

    def emit(self, stage, percent, message):
        text = " ".join(str(message).split())
        field = "-" if percent is None else str(max(0, min(100, int(percent))))
        stream = self.stream or sys.stdout
        with self.lock:
            print(f"{PREFIX} {stage} {field} {text}", file=stream, flush=True)


class Heartbeat:
    """A `-` line every `seconds` while a long step runs, so a launcher can tell it is alive."""

    def __init__(self, progress, stage, message, seconds=30):
        self.progress, self.stage, self.message, self.seconds = progress, stage, message, seconds
        self.stop = threading.Event()
        self.thread = threading.Thread(target=self.run, daemon=True)

    def run(self):
        started = time.monotonic()
        while not self.stop.wait(self.seconds):
            self.progress.emit(self.stage, None, f"{self.message} (running, {int(time.monotonic() - started)} s)")

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *exc):
        self.stop.set()
        self.thread.join()


# ---------------------------------------------------------------------------------------------------------------
# Keys and atomic state
# ---------------------------------------------------------------------------------------------------------------

class Key:
    """A content-addressed key. Names and data are length-prefixed: no two different inputs give one stream."""

    def __init__(self, label):
        self.digest = hashlib.sha256()
        self.add_text("label", label)

    def _record(self, kind, name, payload):
        name = name.encode("utf-8")
        self.digest.update(kind + len(name).to_bytes(8, "big") + name + len(payload).to_bytes(8, "big") + payload)

    def add_text(self, name, text):
        self._record(b"T", name, str(text).encode("utf-8"))

    def add_bytes(self, name, data):
        self._record(b"B", name, hashlib.sha256(data).digest())

    def add_file(self, name, path):
        self._record(b"F", name, file_digest(path))

    def add_tree(self, name, root, skip=lambda relative: False):
        """Every regular file under `root`: its relative name and bytes. Order does not matter."""
        root = Path(root)
        files = sorted(p for p in root.rglob("*") if p.is_file() and not _noise(p.relative_to(root)))
        self._record(b"D", name, len(files).to_bytes(8, "big"))
        for path in files:
            relative = path.relative_to(root).as_posix()
            if not skip(relative):
                self.add_file(f"{name}/{relative}", path)

    def hexdigest(self):
        return self.digest.hexdigest()


def _noise(relative):
    return "__pycache__" in relative.parts or relative.suffix == ".pyc"


def file_digest(path):
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.digest()


def md5_of(path):
    digest = hashlib.md5()
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def write_atomic(path, data):
    """The file is either absent, the old one or the complete new one: never partial."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + f".{os.getpid()}.tmp")
    with open(temporary, "wb") as stream:
        stream.write(data if isinstance(data, bytes) else data.encode("utf-8"))
        stream.flush()
        os.fsync(stream.fileno())
    os.replace(temporary, path)


class State:
    """Completion records under <work>/state: <name>.json holds {"key": ...} and is written last."""

    def __init__(self, directory):
        self.directory = Path(directory)

    def path(self, name):
        return self.directory / f"{name}.json"

    def read(self, name):
        try:
            return json.loads(self.path(name).read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return None

    def is_done(self, name, key):
        record = self.read(name)
        return bool(record) and record.get("key") == key

    def complete(self, name, key, **extra):
        write_atomic(self.path(name), json.dumps({"key": key, **extra}, indent=1, sort_keys=True) + "\n")

    def invalidate(self, name):
        try:
            self.path(name).unlink()
        except FileNotFoundError:
            pass


class Steps:
    """Resumable sub-steps of one stage: a step marker exists only for a step that ran to its end.

    The markers belong to one key. A different key (another input) starts again from nothing; a step that must
    run removes its own marker and those of every later step first."""

    def __init__(self, directory, key, names):
        self.directory, self.key, self.names = Path(directory), key, list(names)
        self.fresh = False
        try:
            self.fresh = (self.directory / "key").read_text(encoding="ascii") != key
        except OSError:
            self.fresh = True
        if self.fresh:
            shutil.rmtree(self.directory, ignore_errors=True)
            write_atomic(self.directory / "key", key)

    def marker(self, name):
        return self.directory / f"{name}.done"

    def done(self, name):
        return self.marker(name).is_file()

    def begin(self, name):
        for later in self.names[self.names.index(name):]:
            try:
                self.marker(later).unlink()
            except FileNotFoundError:
                pass

    def finish(self, name):
        write_atomic(self.marker(name), "done\n")


# ---------------------------------------------------------------------------------------------------------------
# Running tools
# ---------------------------------------------------------------------------------------------------------------

class Context:
    def __init__(self, kit, game, out, work, jobs, progress, stop_file=None):
        self.kit, self.game, self.out, self.work = Path(kit), game, out, work
        self.jobs, self.progress = jobs, progress
        self.stop_file = Path(stop_file) if stop_file else None
        self.platform = detect_platform(self.kit)
        self.windows = self.platform == "win-x64"
        self.state = State(work / "state") if work else None
        self.build = work / "build" if work else None
        self.logs = work / "logs" if work else None
        self.tmp = work / "tmp" if work else None

    # -- tools of the kit -------------------------------------------------------------------------------------

    @property
    def exe_suffix(self):
        return ".exe" if self.windows else ""

    def tool(self, *parts):
        return self.kit.joinpath(*parts)

    @property
    def cmake(self):
        return self.tool("tools/cmake/bin", "cmake" + self.exe_suffix)

    @property
    def ninja(self):
        return self.tool("tools/ninja", "ninja" + self.exe_suffix)

    @property
    def bfstool(self):
        if self.windows:
            return self.tool("tools/bfstool/target/windows/release/bfstool-cli.exe")
        return self.tool("tools/bfstool/target/release/bfstool-cli")

    @property
    def python(self):
        return sys.executable

    def compilers(self):
        """(C, C++) compilers: the kit's llvm-mingw on Windows, the system Clang on Linux."""
        if self.windows:
            bin_dir = self.tool("tools/llvm-mingw/bin")
            return (bin_dir / "x86_64-w64-mingw32-clang.exe", bin_dir / "x86_64-w64-mingw32-clang++.exe")
        found = [shutil.which(name) for name in (os.environ.get("CC", "clang"), os.environ.get("CXX", "clang++"))]
        if not all(found):
            raise BuildError("Clang is required (the compilers `clang` and `clang++` were not found in PATH; "
                             "on Ubuntu: apt install clang)")
        return tuple(Path(name) for name in found)

    def env(self):
        env = dict(os.environ)
        for name in ("TMPDIR", "TEMP", "TMP"):
            env[name] = str(self.tmp)
        env["PYTHONDONTWRITEBYTECODE"] = "1"
        path = [str(self.ninja.parent), str(self.cmake.parent)]
        if self.windows:
            path.insert(0, str(self.tool("tools/llvm-mingw/bin")))
        env["PATH"] = os.pathsep.join(path + [env.get("PATH", "")])
        env["PCRECOMP"] = str(self.tool("external/pcrecomp"))
        return env

    def stop_requested(self):
        return self.stop_file is not None and os.path.exists(self.stop_file)

    def check_stop(self):
        """Between steps: raise Stopped when the launcher wrote the stop file. The builder never deletes it."""
        if self.stop_requested():
            raise Stopped

    def run(self, argv, log, cwd=None, on_line=None, capture=False):
        """Run a tool with its whole output in <work>/logs/<log>. Returns the output when `capture` is set.

        A reader thread drains the tool's output into a queue; this thread waits on the queue for at most
        STOP_POLL seconds at a time, so the tool's exit and the stop file are noticed even when the tool is silent
        or has written only part of a line."""
        self.check_stop()
        self.logs.mkdir(parents=True, exist_ok=True)
        self.tmp.mkdir(parents=True, exist_ok=True)
        logfile = self.logs / log
        lines = []
        with open(logfile, "ab") as sink:
            sink.write(f"\n$ {' '.join(map(str, argv))}\n".encode())
            command = [str(a) for a in argv]
            supervised = os.name == "posix" and not os.environ.get("FO2_NO_SUPERVISOR")
            if supervised:
                # the supervisor holds our end of a pipe on its stdin: if this process dies, the pipe closes and the
                # supervisor ends the tool and what it started (the tool shares the supervisor's process group)
                command = [sys.executable, "-I", "-B", str(Path(__file__).resolve()), "--supervise", *command]
            try:
                process = subprocess.Popen(command, cwd=cwd, env=self.env(),
                                           stdin=subprocess.PIPE if supervised else subprocess.DEVNULL,
                                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                           start_new_session=(os.name == "posix"))
            except OSError as error:
                raise BuildError(f"cannot start {argv[0]}: {error}") from error
            track_tree(process)
            output = queue.Queue()

            def read():
                try:
                    for raw in process.stdout:
                        output.put(raw)
                except (OSError, ValueError):
                    pass
                finally:
                    output.put(None)

            reader = threading.Thread(target=read, daemon=True)
            reader.start()
            try:
                self.pump(process, output, sink, lines, on_line, capture)
                code = process.wait()
            except BaseException:
                # an interrupt, a stop request or a signal turned into one: no orphaned tool keeps writing
                stop_tree(process, signal.SIGTERM)
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    stop_tree(process, getattr(signal, "SIGKILL", signal.SIGTERM))
                    process.wait()
                raise
            finally:
                stop_tree(process, getattr(signal, "SIGKILL", signal.SIGTERM))   # a grandchild may still hold the pipe
                reader.join(5)
                release_tree(process)
                if not reader.is_alive():
                    process.stdout.close()
                if process.stdin:
                    process.stdin.close()
        if code:
            raise BuildError(f"{Path(str(argv[0])).name} failed (exit code {code}); see {logfile}\n"
                             + tail(logfile))
        return "\n".join(lines)

    def pump(self, process, output, sink, lines, on_line, capture):
        """Hand the tool's lines on until its output ends; raise Stopped when the stop file appears."""
        exited_at = None
        while True:
            try:
                raw = output.get(timeout=STOP_POLL)
            except queue.Empty:
                raw = b""
            if raw is None:
                return
            if raw:
                sink.write(raw)
                text = raw.decode("utf-8", "replace").rstrip("\r\n")
                if capture:
                    lines.append(text)
                if on_line:
                    on_line(text)
                continue
            self.check_stop()
            if process.poll() is not None:
                # the tool is gone; a surviving grandchild may keep the pipe open: give the output a moment, then go on
                exited_at = exited_at or time.monotonic()
                if time.monotonic() - exited_at > 2:
                    return

    def py(self, script, *args, log, capture=False):
        """One of the lift scripts, isolated (-I: no PYTHON* variables, no user site, no script directory)."""
        return self.run([self.python, "-I", "-B", script, *args], log, capture=capture)


class WindowsJob:
    """A Windows Job Object that holds a tool and everything it starts, so cancelling reaches Ninja and the compilers.

    KILL_ON_JOB_CLOSE also ends the tree when the builder itself is killed. A child started in the instant between
    CreateProcess and the assignment is not in the job; the fallback `taskkill /T` walks the process tree instead."""

    EXTENDED_LIMIT_INFORMATION = 9
    KILL_ON_JOB_CLOSE = 0x2000

    def __init__(self):
        import ctypes
        from ctypes import wintypes
        self.ctypes = ctypes
        self.kernel = kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateJobObjectW.restype = wintypes.HANDLE
        kernel.CreateJobObjectW.argtypes = [wintypes.LPVOID, wintypes.LPCWSTR]
        kernel.SetInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, wintypes.LPVOID, wintypes.DWORD]
        kernel.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
        kernel.TerminateJobObject.argtypes = [wintypes.HANDLE, wintypes.UINT]
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        self.handle = kernel.CreateJobObjectW(None, None)
        if not self.handle:
            raise OSError(ctypes.get_last_error(), "CreateJobObject failed")
        pointer = ctypes.c_void_p
        size_t = ctypes.c_size_t

        class Basic(ctypes.Structure):
            _fields_ = [("PerProcessUserTimeLimit", ctypes.c_int64), ("PerJobUserTimeLimit", ctypes.c_int64),
                        ("LimitFlags", wintypes.DWORD), ("MinimumWorkingSetSize", size_t),
                        ("MaximumWorkingSetSize", size_t), ("ActiveProcessLimit", wintypes.DWORD),
                        ("Affinity", pointer), ("PriorityClass", wintypes.DWORD), ("SchedulingClass", wintypes.DWORD)]

        class Counters(ctypes.Structure):
            _fields_ = [(name, ctypes.c_uint64) for name in ("ReadOps", "WriteOps", "OtherOps", "ReadBytes",
                                                             "WriteBytes", "OtherBytes")]

        class Extended(ctypes.Structure):
            _fields_ = [("Basic", Basic), ("Io", Counters), ("ProcessMemoryLimit", size_t),
                        ("JobMemoryLimit", size_t), ("PeakProcessMemoryUsed", size_t), ("PeakJobMemoryUsed", size_t)]

        info = Extended()
        info.Basic.LimitFlags = self.KILL_ON_JOB_CLOSE
        if not kernel.SetInformationJobObject(self.handle, self.EXTENDED_LIMIT_INFORMATION, ctypes.byref(info),
                                              ctypes.sizeof(info)):
            error = ctypes.get_last_error()
            self.close()
            raise OSError(error, "SetInformationJobObject failed")

    def assign(self, process):
        """True when the process (and so its future children) is in the job."""
        return bool(self.kernel.AssignProcessToJobObject(self.handle, int(process._handle)))

    def terminate(self):
        return bool(self.kernel.TerminateJobObject(self.handle, 1))

    def close(self):
        if self.handle:
            self.kernel.CloseHandle(self.handle)
            self.handle = None


_JOBS = {}   # process ID -> WindowsJob, for the tools `Context.run` started on Windows


def track_tree(process):
    """On Windows: put the tool in a Job Object of its own. Returns the job, or None when that is not possible."""
    if os.name == "posix":
        return None
    try:
        job = WindowsJob()
    except (OSError, AttributeError, ImportError):
        return None
    if not job.assign(process):
        job.close()
        return None
    _JOBS[process.pid] = job
    return job


def release_tree(process):
    job = _JOBS.pop(process.pid, None)
    if job:
        job.close()


def stop_tree(process, number):
    """Signal the tool and the processes it started: a POSIX session of its own; on Windows the tool's Job Object
    (every signal number ends the whole tree: Windows has no gentle signal), else `taskkill /T`."""
    try:
        if os.name == "posix":
            os.killpg(process.pid, number)
            return
    except (ProcessLookupError, PermissionError):
        return
    job = _JOBS.get(process.pid)
    if job and job.terminate():
        return
    try:
        subprocess.run(["taskkill", "/T", "/F", "/PID", str(process.pid)], stdin=subprocess.DEVNULL,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=30)
    except (OSError, subprocess.SubprocessError):
        pass
    try:
        process.terminate()
    except OSError:
        pass


def supervise(argv):
    """`fo2build.py --supervise <tool> <args>` (Linux): run the tool in this process group and end it when the builder
    is gone. The builder keeps the write end of this process's stdin; EOF there means the builder died (any way:
    kill -9, a crash, a closed terminal). The tool and what it started get SIGTERM, then SIGKILL after 10 s.
    Our exit code is the tool's."""
    import select
    try:
        tool = subprocess.Popen(argv, stdin=subprocess.DEVNULL)
    except OSError as error:
        print(f"cannot start {argv[0]}: {error}", flush=True)
        return 127
    leader = os.getpgrp() == os.getpid()
    stopping = []
    signal.signal(signal.SIGTERM, lambda *_: stopping.append(time.monotonic()))
    signal.signal(signal.SIGINT, signal.SIG_IGN)
    orphaned = False

    def kill(number):
        try:
            if leader:
                os.killpg(os.getpgrp(), number)
            else:
                tool.send_signal(number)
        except (ProcessLookupError, PermissionError):
            pass

    while tool.poll() is None:
        if not stopping:
            ready, _, _ = select.select([0], [], [], 0.25)
            if ready and not os.read(0, 4096):
                orphaned = True
                stopping.append(time.monotonic())
                kill(signal.SIGTERM)
        else:
            time.sleep(0.05)
        if stopping and time.monotonic() - stopping[0] > 10:
            kill(signal.SIGKILL)
    if orphaned:
        kill(signal.SIGKILL)   # stragglers of the tool (and, last, this process)
    code = tool.returncode
    return 128 - code if code < 0 else code


def cmake_path(path):
    """A path for a CMake option or file: with forward slashes on Windows (a backslash is an escape in CMake's
    strings, and `C:/dir/x` is valid there); unchanged on POSIX."""
    return str(path).replace("\\", "/") if sys.platform == "win32" else str(path)


def tail(path, count=12):
    try:
        lines = Path(path).read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return ""
    return "\n".join(lines[-count:])


def detect_platform(kit):
    try:
        manifest = json.loads((Path(kit) / "manifest.json").read_text(encoding="utf-8"))
        if manifest.get("platform") in ("linux-x64", "win-x64"):
            return manifest["platform"]
    except (OSError, ValueError):
        pass
    return "win-x64" if sys.platform == "win32" else "linux-x64"


def sync_tree(source, destination, keep=()):
    """Make `destination` a copy of `source`; files with equal contents keep their modification times, so
    Ninja does not rebuild what did not change. Names in `keep` (top level) are left alone."""
    source, destination = Path(source), Path(destination)
    wanted = set()
    for path in sorted(source.rglob("*")):
        relative = path.relative_to(source)
        target = destination / relative
        wanted.add(relative)
        if path.is_dir():
            target.mkdir(parents=True, exist_ok=True)
            continue
        if target.is_file() and target.stat().st_size == path.stat().st_size and file_digest(target) == file_digest(path):
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, target)
    if destination.is_dir():
        for path in sorted(destination.rglob("*"), reverse=True):
            relative = path.relative_to(destination)
            if relative in wanted or relative.parts[0] in keep:
                continue
            if path.is_dir():
                shutil.rmtree(path, ignore_errors=True)
            elif path.exists() or path.is_symlink():
                path.unlink()


# ---------------------------------------------------------------------------------------------------------------
# Stage 1: validate
# ---------------------------------------------------------------------------------------------------------------

def read_list(path):
    return path.read_text(encoding="utf-8", errors="replace").split()


def archive_list(game):
    """The game's archives in the order it adds them (the lists `filesystem`, then `patch`), strictly: every
    listed archive must exist. Raises BuildError for the problems of an incomplete install."""
    problems = []
    archives = []
    if not (game / "filesystem").is_file():
        problems.append("the file `filesystem` (the list of the game's archives) is missing")
    for listing, required in (("filesystem", True), ("patch", False)):
        path = game / listing
        if not path.is_file():
            continue
        names = read_list(path)
        if required and not names:
            problems.append(f"`{listing}` lists no archive")
        for name in names:
            if (game / name).is_file():
                archives.append(game / name)
            else:
                problems.append(f"`{listing}` lists {name}, which is missing or not a file")
    if not problems and not archives:
        problems.append("the game has no archives")
    if problems:
        raise BuildError("The game folder is incomplete:\n  - " + "\n  - ".join(problems))
    return archives


def check_game(game, bfstool=None, archive_script=None, stop=None):
    """Stage 1. Returns the game's facts for the keys. Never touches the folder. Raises BuildError."""
    game = Path(game)
    if not game.is_dir():
        raise BuildError(f"The game folder {game} does not exist")
    problems = []
    exe, dll = game / EXE_NAME, game / DLL_NAME
    if not exe.is_file():
        problems.append(f"{EXE_NAME} is missing")
    if not dll.is_file():
        problems.append(f"{DLL_NAME} is missing (the game's own copy of the Direct3D 9 helper library)")
    elif dll.stat().st_size == 0:
        problems.append(f"{DLL_NAME} is empty")
    if problems:
        raise BuildError("The game folder is incomplete:\n  - " + "\n  - ".join(problems))
    try:
        have = md5_of(exe)
    except OSError as error:
        raise BuildError(f"Cannot read {exe}: {error}") from error
    if have != EXE_MD5:
        raise BuildError(
            f"Wrong version of {EXE_NAME}: its MD5 is {have}, this build needs {EXE_MD5} (FlatOut 2 2.1.0.9). "
            "Other releases (the original retail disc, Steam or GOG builds with a different executable, patched or "
            "no-CD executables) are not supported: the lift is made for exactly this file.")
    archives = archive_list(game)
    if bfstool is not None and Path(bfstool).is_file() and archive_script is not None:
        check_archive_contents(archives, bfstool, archive_script, stop)
    return {"exe": exe, "dll": dll, "archives": archives}


def check_archive_contents(archives, bfstool, archive_script, stop=None):
    """The menus and language files the archive script edits must be readable in the archives."""
    spec = importlib_load(archive_script)
    found = set()
    for archive in archives:
        if stop:
            stop()
        try:
            found.update(spec.archive_names(archive))
        except (subprocess.CalledProcessError, OSError) as error:
            detail = getattr(error, "stderr", None) or error
            raise BuildError(f"Cannot read the archive {archive}: {str(detail).strip()[:300]}") from error
    missing = [name for name in spec.SCRIPTS if name not in found]
    if not any(spec.LANGUAGE.fullmatch(name) for name in found):
        missing.append("data/language/languageN.dat")
    if missing:
        raise BuildError("The game's archives lack files the build needs: " + ", ".join(missing)
                         + ". Is the install complete (data.bfs, langpack.bfs)?")


def importlib_load(path):
    import importlib.util
    spec = importlib.util.spec_from_file_location("fo2_make_recomp_archive", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def check_paths(game, out, work):
    """The game folder is read-only for the builder: nothing it produces may be inside it, nor it inside them."""
    game = Path(os.path.realpath(game))
    out = Path(os.path.realpath(out)) if out is not None else None
    work = Path(os.path.realpath(work))
    for label, real in (("--out", out), ("--work", work)):
        if real is None:
            continue
        if real == game or game in real.parents or real in game.parents:
            raise BuildError(f"{label} {real} and the game folder {game} overlap; "
                             "the game folder is never written to, so choose separate folders")
    if out == work:
        raise BuildError("--out and --work must be different folders")


# ---------------------------------------------------------------------------------------------------------------
# Stage 2: lift
# ---------------------------------------------------------------------------------------------------------------

LIFT_STEPS = ("exe-catalog", "exe-lift", "dll-catalog", "dll-lift", "lw", "headers")
# Rough shares of the ~15 minutes: the percentage of the stage reached when each step has finished.
LIFT_SHARE = {"exe-catalog": 35, "exe-lift": 62, "dll-catalog": 78, "dll-lift": 90, "lw": 96, "headers": 100}


def package_version(name):
    try:
        module = __import__(name)
    except ImportError as error:
        raise BuildError(f"The Python module {name} is required for the lift ({sys.executable}): {error}") from error
    return str(getattr(module, "__version__", None) or getattr(module, "version", "unknown"))


def lift_key(ctx, game_files):
    """Everything the lift's output depends on: the binaries, the lifter, the portmaster scripts and config, the
    lift patches, the Python decoder libraries and this file's lift orchestration."""
    key = Key("fo2build lift 1")
    key.add_file(EXE_NAME, game_files["exe"])
    key.add_file(DLL_NAME, game_files["dll"])
    key.add_tree("pcrecomp", ctx.tool("external/pcrecomp"))
    key.add_tree("portmaster/scripts", ctx.tool("external/flatout2-portmaster/scripts"))
    key.add_tree("portmaster/config", ctx.tool("external/flatout2-portmaster/config"))
    key.add_file(DLL_CATALOG_SCRIPT, ctx.tool(DLL_CATALOG_SCRIPT))
    key.add_text("dll catalog algorithm", DLL_CATALOG_ALGORITHM)
    key.add_file("recomp/lift_patches.py", ctx.tool("tools/recomp/lift_patches.py"))
    key.add_file("recomp/lift-patches.txt", ctx.tool("tools/recomp/lift-patches.txt"))
    key.add_text("capstone", package_version("capstone"))
    key.add_text("pefile", package_version("pefile"))
    key.add_text("python", ".".join(map(str, sys.version_info[:2])))
    key.add_text("orchestration", orchestration_source())
    return key.hexdigest()


def orchestration_source():
    """The text of the functions that drive the lift: changing them lifts again."""
    functions = (Context.py, lift_catalog_passes, run_lift, lift_layout, lift_outputs_present)
    try:
        sources = [inspect.getsource(function) for function in functions]
        sources.extend(f"{step}: {inspect.getsource(function)}" for step, function in sorted(LIFT_FUNCTIONS.items()))
        return "\n".join([*sources, repr((LIFT_STEPS, DLL_BASE))])
    except OSError:  # no source (a zipapp): the whole file
        return Path(__file__).read_text(encoding="utf-8")


def lift_layout(ctx):
    build = ctx.build
    return {"exe_dir": build / "lift", "dll_dir": build / "lift_d3dx", "gen": build / "gen",
            "inc": build / "include", "scripts": ctx.tool("external/flatout2-portmaster/scripts")}


def lift_outputs_present(ctx):
    layout = lift_layout(ctx)
    needed = [layout["gen"] / "nfs_lw.h", layout["gen"] / "recomp_dispatch.c",
              layout["inc"] / "fo2_exe_profile.h", layout["inc"] / "fo2_text_tables.h",
              layout["inc"] / "fo2_lift_patches.h"]
    return all(path.is_file() for path in needed) and any(layout["gen"].glob("recomp_[0-9]*.c")) \
        and any(layout["gen"].glob("d3dx_recomp_*.c"))


def lift_catalog_passes(ctx, image, directory, log):
    """Seed passes shared by both modules: merge seeds, catalog, jump-table seeds, until the count settles."""
    scripts = lift_layout(ctx)["scripts"]
    previous = None
    for number in range(1, 5):
        count = ctx.py(scripts / "merge_seeds.py", directory, log=log, capture=True).strip().splitlines()[-1]
        if count == previous:
            break
        previous = count
        ctx.py(scripts / "run_lift.py", "catalog", image, directory / "seeds_all.json", directory / "catalog.json",
               log=log)
        ctx.py(scripts / "jump_table_seeds.py", image, directory / "catalog.json",
               directory / "jumptable_seeds.json", log=log)


def lift_exe_catalog(ctx, game_files):
    layout = lift_layout(ctx)
    work, scripts, pc = layout["exe_dir"], layout["scripts"], ctx.tool("external/pcrecomp")
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    exe = work / EXE_NAME
    shutil.copyfile(game_files["exe"], exe)
    ctx.py(pc / "tools/cpp/vtable_scan.py", exe, "--seeds", work / "vtable_seeds.json", log="lift-exe.log")
    ctx.py(pc / "tools/cpp/rtti.py", exe, "--seeds", work / "rtti_seeds.json", log="lift-exe.log")
    ctx.py(scripts / "reloc_seeds.py", exe, work / "reloc_seeds.json", log="lift-exe.log")
    lift_catalog_passes(ctx, exe, work, "lift-exe.log")
    ctx.py(scripts / "sled_seeds.py", exe, work / "catalog.json", log="lift-exe.log")
    ctx.py(scripts / "data_pointer_rescue.py", exe, work / "catalog.json", log="lift-exe.log")


def lift_exe_lift(ctx, game_files):
    layout = lift_layout(ctx)
    exe, work, gen, inc = layout["exe_dir"] / EXE_NAME, layout["exe_dir"], layout["gen"], layout["inc"]
    shutil.rmtree(gen, ignore_errors=True)
    shutil.rmtree(inc, ignore_errors=True)
    gen.mkdir(parents=True)
    inc.mkdir(parents=True)
    ctx.py(layout["scripts"] / "run_lift.py", "lift", exe, work / "catalog.json", gen, log="lift-exe.log")
    ctx.py(ctx.tool("tools/recomp/lift_patches.py"), ctx.tool("tools/recomp/lift-patches.txt"), gen,
           inc / "fo2_lift_patches.h", log="lift-exe.log")


def lift_dll_catalog(ctx, game_files):
    layout = lift_layout(ctx)
    work, scripts, exe = layout["dll_dir"], layout["scripts"], layout["exe_dir"] / EXE_NAME
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    # The analysis copy keeps the DLL's file name (reachable_filter matches the exe's imports by it); the
    # original sits beside it under another name.
    original, dll = work / "d3dx9_30.orig.dll", work / DLL_NAME
    shutil.copyfile(game_files["dll"], original)
    ctx.py(scripts / "prepare_module.py", original, DLL_BASE, dll, work / "reloc_seeds.json", log="lift-dll.log")
    ctx.py(ctx.tool(DLL_CATALOG_SCRIPT), exe, dll, work, "--portmaster", scripts.parent,
           log="lift-dll.log")


def lift_dll_lift(ctx, game_files):
    layout = lift_layout(ctx)
    work = layout["dll_dir"]
    for stale in layout["gen"].glob("d3dx_*"):
        stale.unlink()
    ctx.py(layout["scripts"] / "run_lift.py", "lift", work / DLL_NAME, work / "catalog_reachable.json",
           layout["gen"], "--prefix", "d3dx_", log="lift-dll.log")


def lift_lw(ctx, game_files):
    """The local x87 window. The physics stays in double precision (no x87float.py)."""
    layout = lift_layout(ctx)
    gen, scripts = layout["gen"], layout["scripts"] / "lw"
    info = gen / "nfs_lw_info.json"
    ctx.py(scripts / "annotate.py", "strip", gen, log="lift-lw.log")
    ctx.py(scripts / "analyze.py", gen, info, log="lift-lw.log")
    ctx.py(scripts / "annotate.py", "apply", gen, info, log="lift-lw.log")
    ctx.py(scripts / "annotate.py", "header", gen, info, gen / "nfs_lw.h", log="lift-lw.log")


def lift_headers(ctx, game_files):
    layout = lift_layout(ctx)
    exe, gen, inc = layout["exe_dir"] / EXE_NAME, layout["gen"], layout["inc"]
    ctx.py(layout["scripts"] / "make_exe_profile.py", exe, inc / "fo2_exe_profile.h", log="lift-headers.log")
    ctx.py(layout["scripts"] / "make_text_tables.py", exe, gen, inc / "fo2_text_tables.h", log="lift-headers.log")


LIFT_FUNCTIONS = {"exe-catalog": lift_exe_catalog, "exe-lift": lift_exe_lift, "dll-catalog": lift_dll_catalog,
                  "dll-lift": lift_dll_lift, "lw": lift_lw, "headers": lift_headers}
LIFT_TEXT = {"exe-catalog": "FlatOut2.exe: seeds and catalog", "exe-lift": "FlatOut2.exe: lift and lift patches",
             "dll-catalog": f"{DLL_NAME}: relocate, {DLL_CATALOG_ALGORITHM} catalog and reachable filter",
             "dll-lift": "d3dx9_30.dll: lift", "lw": "x87 window annotations", "headers": "exe profile and text tables"}


def run_lift(ctx, game_files):
    key = lift_key(ctx, game_files)
    progress = ctx.progress
    if ctx.state.is_done("lift", key) and lift_outputs_present(ctx):
        progress.emit("lift", 100, f"up to date (key {key[:12]}; DLL catalog: {DLL_CATALOG_ALGORITHM})")
        return key
    ctx.state.invalidate("lift")       # from here on an interrupted run is not "done"
    steps = Steps(ctx.work / "state/lift-steps", key, LIFT_STEPS)
    if steps.fresh:
        # outputs of another key (or none): start clean
        for name in ("gen", "include", "lift", "lift_d3dx"):
            shutil.rmtree(ctx.build / name, ignore_errors=True)
    previous = 0
    for name in LIFT_STEPS:
        if steps.done(name):
            progress.emit("lift", LIFT_SHARE[name], f"{LIFT_TEXT[name]}: done earlier, resuming")
            previous = LIFT_SHARE[name]
            continue
        ctx.check_stop()
        steps.begin(name)
        progress.emit("lift", previous, f"{LIFT_TEXT[name]}")
        with Heartbeat(progress, "lift", LIFT_TEXT[name]):
            LIFT_FUNCTIONS[name](ctx, game_files)
        steps.finish(name)
        previous = LIFT_SHARE[name]
        progress.emit("lift", previous, f"{LIFT_TEXT[name]}: finished")
    if not lift_outputs_present(ctx):
        raise BuildError(f"The lift finished but its outputs are incomplete; see {ctx.logs}")
    ctx.state.complete("lift", key)
    progress.emit("lift", 100, f"complete (key {key[:12]})")
    return key


# ---------------------------------------------------------------------------------------------------------------
# Stage 3: compile
# ---------------------------------------------------------------------------------------------------------------

def tool_version(path, flag="--version"):
    try:
        out = subprocess.run([str(path), flag], capture_output=True, text=True, timeout=60).stdout
    except (OSError, subprocess.SubprocessError) as error:
        raise BuildError(f"cannot run {path}: {error}") from error
    return "\n".join(out.splitlines()[:3])


def compile_key(ctx, lift_key_value, compilers):
    key = Key("fo2build compile 1")
    key.add_text("lift", lift_key_value)
    key.add_text("platform", ctx.platform)
    key.add_text("flags", repr((ARCH_FLAGS, OPT, HOST_OPT, guest_flags(ctx, Path("."), Path("."), Path("."), Path("."), Path(".")))))
    key.add_text("cc", tool_version(compilers[0]))
    key.add_text("cxx", tool_version(compilers[1]))
    key.add_text("cmake", tool_version(ctx.cmake))
    key.add_text("ninja", tool_version(ctx.ninja))
    for relative in ("CMakeLists.txt",):
        key.add_file(relative, ctx.tool(relative))
    for relative in ("cmake", "src", "tools/recomp", "external/imgui", "external/flatout2-portmaster/runtime",
                     "external/flatout2-portmaster/third_party", "external/pcrecomp/runtime", "deps"):
        key.add_tree(relative, ctx.tool(relative))
    key.add_text("orchestration", compile_source())
    return key.hexdigest()


def compile_source():
    functions = (guest_flags, host_options, compile_stage_body)
    try:
        return "\n".join(inspect.getsource(function) for function in functions)
    except OSError:
        return Path(__file__).read_text(encoding="utf-8")


def guest_flags(ctx, runtime, rinc, pcrecomp, gen, build):
    """The guest compile flags of build.sh / build-win64.sh (build_guest), x86-64 host code."""
    del build
    flags = []
    if not ctx.windows:
        flags += ["-fno-pie"]
    flags += [ARCH_FLAGS, "-DNFS_FIXED_GUEST_BASE=0x1000000000ULL", "-DRECOMP_TLS=__thread", "-DRECOMP_TLS_STRUCT"]
    if not ctx.windows:
        flags += ["-ftls-model=local-exec"]
    flags += ["-fno-math-errno", "-fno-stack-protector", "-w", "-fwrapv", "-fno-strict-aliasing", "-fexceptions",
              "-ffp-contract=off", "-g0"]
    if not ctx.windows:
        flags += ["-fvisibility=hidden"]
    flags += ["-include", cmake_path(runtime / "guest/arm64_guest.h"),
              "-DRECOMP_STRICT_ICALL", "-DRECOMP_LOCAL_REGS", "-DRECOMP_X87_WINDOW", "-DRECOMP_MEM_QUAL=",
              "-DNFS_X87_LOCAL", "-DNFS_X87_LW",
              f"-I{cmake_path(rinc)}", f"-I{cmake_path(pcrecomp / 'runtime/recomp32')}", f"-I{cmake_path(gen)}"]
    if ctx.windows:
        flags += ["-Wa,-mbig-obj"]   # the large units pass 32k sections
    return flags


def host_options(ctx, compilers, kit_deps, rpath):
    options = ["-DFO2_LINK_HOST=ON", "-DFO2_BUILD_RUNTIME=ON", "-DFO2_BUILD_TESTS=OFF",
               "-DFO2_WERROR=OFF",   # a newer compiler's warnings must not stop a player's build
               f"-DFO2_KIT_DEPS={cmake_path(kit_deps)}", f"-DFO2_BUILD_DIR={cmake_path(ctx.build)}",
               f"-DCMAKE_C_COMPILER={cmake_path(compilers[0])}", f"-DCMAKE_CXX_COMPILER={cmake_path(compilers[1])}",
               f"-DCMAKE_MAKE_PROGRAM={cmake_path(ctx.ninja)}", "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
               f"-DCMAKE_C_FLAGS_RELWITHDEBINFO={' '.join(HOST_OPT)}",
               f"-DCMAKE_CXX_FLAGS_RELWITHDEBINFO={' '.join(HOST_OPT)}"]
    if ctx.windows:
        options.append(f"-DFO2_SDL_DIR={cmake_path(kit_deps / 'sdl3')}")
    elif rpath:
        # relocatable: the installed executable finds its libraries in <exe dir>/lib
        options += ["-DCMAKE_BUILD_WITH_INSTALL_RPATH=ON", "-DCMAKE_INSTALL_RPATH=$ORIGIN/lib"]
    if sys.platform != "win32" and ctx.windows:
        options += ["-DCMAKE_SYSTEM_NAME=Windows", "-DCMAKE_SYSTEM_PROCESSOR=x86_64"]
    return options


class NinjaProgress:
    """Turn ninja's `[n/total] ...` lines into progress lines between `low` and `high` percent."""

    LINE = re.compile(r"^\[(\d+)/(\d+)\]")

    def __init__(self, progress, stage, low, high, label):
        self.progress, self.stage, self.low, self.high, self.label = progress, stage, low, high, label
        self.last = -1

    def __call__(self, line):
        match = self.LINE.match(line)
        if not match:
            return
        if "Re-checking globbed" in line:
            return
        done, total = int(match.group(1)), max(1, int(match.group(2)))
        percent = self.low + (self.high - self.low) * done // total
        if percent != self.last:
            self.last = percent
            self.progress.emit(self.stage, percent, f"{self.label} {done}/{total}")


def compile_stage_body(ctx, compilers):
    """Guest objects, then the host and the link. Returns the executable's path."""
    progress, build = ctx.progress, ctx.build
    gcc, gxx = compilers
    port = ctx.tool("external/flatout2-portmaster")
    runtime = build / "src/runtime"
    # the runtime arrives already patched in the kit: stage it where Runtime.cmake looks for it
    for tree in ("runtime", "third_party"):
        sync_tree(port / tree, build / "src" / tree)
    guest_dir = build / "cmake/guest"
    host_dir = build / "cmake/host"
    guest_dir.mkdir(parents=True, exist_ok=True)
    host_dir.mkdir(parents=True, exist_ok=True)
    options = "\n".join([OPT, *guest_flags(ctx, runtime, ctx.tool("tools/recomp/include"),
                                          ctx.tool("external/pcrecomp"), build / "gen", build)]) + "\n"
    options_file = guest_dir / "guest-options.txt"
    if not options_file.is_file() or options_file.read_text(encoding="utf-8") != options:
        write_atomic(options_file, options)
    system = ["-DCMAKE_SYSTEM_NAME=Windows", "-DCMAKE_SYSTEM_PROCESSOR=x86_64"] if (ctx.windows and sys.platform != "win32") else []

    progress.emit("compile", 1, "guest: configure")
    ctx.run([ctx.cmake, "-S", ctx.tool("cmake/guest"), "-B", guest_dir, "-G", "Ninja", *system,
             f"-DCMAKE_MAKE_PROGRAM={cmake_path(ctx.ninja)}", f"-DCMAKE_C_COMPILER={cmake_path(gcc)}",
             f"-DFO2_PYTHON={cmake_path(ctx.python)}", f"-DFO2_BUILD_DIR={cmake_path(build)}"], "compile-guest.log")
    with Heartbeat(progress, "compile", "guest objects"):
        ctx.run([ctx.cmake, "--build", guest_dir, "--target", "fo2_guest", "--parallel", str(ctx.jobs)],
                "compile-guest.log", on_line=NinjaProgress(progress, "compile", 3, 88, "guest objects"))
    objects = guest_dir / "guest-objects.txt"
    if not objects.is_file():
        raise BuildError(f"The guest build wrote no object list ({objects}); see {ctx.logs / 'compile-guest.log'}")
    shutil.copyfile(objects, host_dir / "guest-objects.txt")

    progress.emit("compile", 89, "runtime and link: configure")
    ctx.run([ctx.cmake, "-S", ctx.kit, "-B", host_dir, "-G", "Ninja", *host_options(ctx, compilers, ctx.kit / "deps", True)],
            "compile-host.log")
    with Heartbeat(progress, "compile", "runtime and link"):
        ctx.run([ctx.cmake, "--build", host_dir, "--target", "fo2_game", "--parallel", str(ctx.jobs)],
                "compile-host.log", on_line=NinjaProgress(progress, "compile", 90, 99, "runtime"))
    binary = host_dir / ("FlatOut2.exe" if ctx.windows else "fo2.x86_64")
    if not binary.is_file():
        raise BuildError(f"The link produced no {binary.name}; see {ctx.logs / 'compile-host.log'}")
    return binary


def run_compile(ctx, lift_key_value):
    progress = ctx.progress
    compilers = ctx.compilers()
    key = compile_key(ctx, lift_key_value, compilers)
    binary = ctx.build / "cmake/host" / ("FlatOut2.exe" if ctx.windows else "fo2.x86_64")
    if ctx.state.is_done("compile", key) and binary.is_file():
        progress.emit("compile", 100, f"up to date (key {key[:12]})")
        return key, binary
    ctx.state.invalidate("compile")
    progress.emit("compile", 0, "starting")
    binary = compile_stage_body(ctx, compilers)
    ctx.state.complete("compile", key)
    progress.emit("compile", 100, f"linked {binary.name} (key {key[:12]})")
    return key, binary


# ---------------------------------------------------------------------------------------------------------------
# Stage 4: archive
# ---------------------------------------------------------------------------------------------------------------

def archive_key(ctx, game_files):
    """The archive depends on the game's archive files (size and modification time: they are gigabytes), the two
    lists, the archive script, its pad icons and the packer."""
    key = Key("fo2build archive 1")
    game = ctx.game
    for listing in ("filesystem", "patch"):
        if (game / listing).is_file():
            key.add_file(listing, game / listing)
    for archive in game_files["archives"]:
        info = archive.stat()
        key.add_text(f"archive/{archive.name}", f"{info.st_size} {info.st_mtime_ns}")
    key.add_file("make_recomp_archive.py", ctx.tool("tools/recomp/data/make_recomp_archive.py"))
    key.add_file("fo2recomp.bfs", ctx.tool("tools/recomp/data/fo2recomp/fo2recomp.bfs"))
    key.add_file("bfstool", ctx.bfstool)
    return key.hexdigest()


def run_archive(ctx, game_files):
    key = archive_key(ctx, game_files)
    result = ctx.work / "archive/fo2recomp/fo2recomp.bfs"
    if ctx.state.is_done("archive", key) and result.is_file():
        ctx.progress.emit("archive", 100, f"up to date (key {key[:12]})")
        return key, result
    ctx.check_stop()
    ctx.state.invalidate("archive")
    ctx.progress.emit("archive", 0, "reading the game's menus and texts")
    script = ctx.tool("tools/recomp/data/make_recomp_archive.py")
    # the script's own folder argument is the folder that will hold fo2recomp.bfs; its temporary files go to
    # <work>/tmp (the environment of ctx.run), never to the game folder
    ctx.run([ctx.python, "-I", "-B", script, ctx.game, result.parent], "archive.log")
    ctx.check_stop()
    if not result.is_file():
        raise BuildError(f"The archive script wrote no {result}; see {ctx.logs / 'archive.log'}")
    ctx.state.complete("archive", key)
    ctx.progress.emit("archive", 100, f"built fo2recomp.bfs ({result.stat().st_size} bytes)")
    return key, result


# ---------------------------------------------------------------------------------------------------------------
# Stage 5: install
# ---------------------------------------------------------------------------------------------------------------

def copy_atomic(source, destination):
    destination = Path(destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = destination.with_name(destination.name + f".{os.getpid()}.tmp")
    shutil.copy2(source, temporary)
    os.replace(temporary, destination)


def install_files(ctx, binary, archive):
    """(source, destination relative to --out) for everything the game needs next to its executable."""
    deps = ctx.kit / "deps"
    items = [(binary, binary.name), (archive, "fo2recomp/fo2recomp.bfs")]
    if ctx.windows:
        items += [(deps / "sdl3/bin/SDL3.dll", "SDL3.dll"), (deps / "ffmpeg/bin/avcodec-62.dll", "avcodec-62.dll"),
                  (deps / "ffmpeg/bin/avutil-60.dll", "avutil-60.dll"), (deps / "dxvk/bin/d3d9.dll", "d3d9.dll"),
                  (deps / "dxvk/bin/dxgi.dll", "dxgi.dll")]
    else:
        items += [(deps / "sdl3/lib" / name, f"lib/{name}") for name in ("libSDL3.so", "libSDL3.so.0")]
        items += [(deps / "dxvk/lib" / name, f"lib/{name}") for name in ("libdxvk_d3d9.so", "libdxvk_d3d9.so.0")]
        items += [(deps / "ffmpeg/lib" / name, f"lib/{name}") for name in ("libavcodec.so.62", "libavutil.so.60")]
    if (ctx.kit / "LICENSES.txt").is_file():
        items.append((ctx.kit / "LICENSES.txt", "LICENSES.txt"))
    return items


SPACE_MARGIN = 64 << 20   # bytes left free after a copy of the game files


def game_tree(game, data):
    """Every file of the game folder as (relative path, real source path, size), `Savegame` at any level left out
    (the game's own saves are not ours; <out>/gamedata/Savegame is real and local). Symlinked folders are followed
    like run.sh does, refusing a link into the launch output or a loop. Raises BuildError."""
    game, data = Path(os.path.realpath(game)), Path(os.path.realpath(data))
    files = []

    def walk(directory, relative, ancestors):
        ancestors = ancestors + [os.path.realpath(directory)]
        try:
            entries = sorted(os.scandir(directory), key=lambda entry: entry.name)
        except OSError as error:
            raise BuildError(f"Cannot read the game folder {directory}: {error}") from error
        for entry in entries:
            if entry.name.lower() == "savegame":
                continue
            real = Path(os.path.realpath(entry.path))
            if entry.is_dir():                      # follows a link
                if entry.is_symlink():
                    if real == data or data in real.parents or real in data.parents:
                        raise BuildError(f"Game directory link and launch output overlap: {entry.path}")
                    if any(os.path.samefile(real, parent) for parent in ancestors):
                        raise BuildError(f"Recursive game directory link: {entry.path}")
                walk(entry.path, relative / entry.name, ancestors)
            elif entry.is_file():
                files.append((relative / entry.name, real, entry.stat().st_size))

    walk(game, Path(), [])
    return files


def game_files_key(files):
    """What the install of `gamedata` depends on: the names and sizes of the game's files (the contents are the
    game's own; the lift and archive keys already cover what the build reads)."""
    key = Key("fo2build gamedata 1")
    key.add_text("files", "\n".join(f"{relative.as_posix()} {size}" for relative, _, size in files))
    return key.hexdigest()


def _same_file(source, target):
    try:
        if os.path.samefile(source, target):
            return True
        a, b = os.stat(source), os.stat(target)
        return a.st_size == b.st_size and abs(a.st_mtime_ns - b.st_mtime_ns) < 2_000_000_000 and not os.path.islink(target)
    except OSError:
        return False


def install_gamedata(ctx, out):
    """<out>/gamedata as run.sh builds it: hard links to the game's files (the runtime refuses a symlink that leaves
    its data root), a copy where linking is impossible (the space checked first), `Savegame/` real and local.
    The game folder is only read. Returns the key of the game file list."""
    data = out / "gamedata"
    files = game_tree(ctx.game, data)
    if data.is_symlink():
        raise BuildError(f"{data} is a link; remove it so the install can make its own folder")
    saves = data / "Savegame"
    if saves.is_symlink() or (saves.exists() and not saves.is_dir()):
        raise BuildError(f"{saves} is not a real folder; remove it so the saves stay local to this install")
    saves.mkdir(parents=True, exist_ok=True)
    pending = []
    total = len(files)
    for number, (relative, source, size) in enumerate(files, 1):
        ctx.check_stop()
        target = data / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        if target.is_symlink():
            target.unlink()                          # symlinks from an earlier version of the script
        if target.is_dir():
            raise BuildError(f"{target} is a folder, but the game has a file of that name")
        if target.exists() and _same_file(source, target):
            continue
        temporary = target.with_name(target.name + f".{os.getpid()}.tmp")
        temporary.unlink(missing_ok=True)
        try:
            os.link(source, temporary)
        except OSError:
            pending.append((source, target, size))
        else:
            os.replace(temporary, target)
        if number % 200 == 0:
            ctx.progress.emit("install", None, f"gamedata: {number}/{total} game files")
    if pending:
        needed = sum(size for _, _, size in pending)
        probe = out
        free = shutil.disk_usage(probe).free
        if free < needed + SPACE_MARGIN:
            raise BuildError(f"The game files cannot be linked into {data} (another drive?) and copying them needs "
                             f"{needed >> 20} MiB, but only {free >> 20} MiB are free on {probe}. Free some space, or "
                             "choose an install folder on the drive of the game.")
        ctx.progress.emit("install", None, f"gamedata: copying {len(pending)} file(s), {needed >> 20} MiB (linking is not possible here)")
        for source, target, _ in pending:
            ctx.check_stop()
            copy_atomic(source, target)
    return game_files_key(files)


def run_install(ctx, binary, archive, keys):
    progress = ctx.progress
    items = install_files(ctx, binary, archive)
    missing = [str(source) for source, _ in items if not Path(source).is_file()]
    if missing:
        raise BuildError("The kit lacks files the install needs: " + ", ".join(missing))
    ctx.out.mkdir(parents=True, exist_ok=True)
    for number, (source, relative) in enumerate(items, 1):
        ctx.check_stop()
        copy_atomic(source, ctx.out / relative)
        progress.emit("install", 90 * number // (len(items) + 1), f"installed {relative}")
    if ctx.platform == "linux-x64":
        os.chmod(ctx.out / binary.name, 0o755)
    progress.emit("install", 90, "gamedata: linking the game's files (the game folder is not written)")
    gamedata = install_gamedata(ctx, ctx.out)
    ctx.check_stop()
    record = {"platform": ctx.platform, "keys": {**keys, "gamedata": gamedata}, "executable": binary.name,
              "gamedata": "gamedata"}
    write_atomic(ctx.out / "fo2build-install.json", json.dumps(record, indent=1, sort_keys=True) + "\n")
    progress.emit("install", 100, f"installed to {ctx.out}")


# ---------------------------------------------------------------------------------------------------------------
# Dry run, lock and main
# ---------------------------------------------------------------------------------------------------------------

DRY_RUN = (
    ("validate", "reads", "<game>/FlatOut2.exe (MD5), <game>/d3dx9_30.dll, <game>/filesystem and patch, "
                          "the archives they list (index only)"),
    ("validate", "writes", "nothing"),
    ("lift", "reads", "<game>/FlatOut2.exe, <game>/d3dx9_30.dll, <kit>/external/pcrecomp, "
                      "<kit>/external/flatout2-portmaster/{scripts,config}, <kit>/tools/recomp/{dll_catalog.py,"
                      "lift_patches.py,lift-patches.txt}"),
    ("lift", "writes", "<work>/build/{lift,lift_d3dx,gen,include}, <work>/state/lift.json, <work>/logs/lift-*.log; "
                       "key: both binaries, lifter, scripts and config, lift patches, DLL catalog algorithm, "
                       "capstone/pefile versions, the lift orchestration"),
    ("compile", "reads", "<work>/build/{gen,include}, <kit>/{CMakeLists.txt,cmake,src,tools/recomp,deps,"
                         "external/imgui,external/flatout2-portmaster/{runtime,third_party}}, the compilers"),
    ("compile", "writes", "<work>/build/{src,cmake/guest,cmake/host}, <work>/state/compile.json; key: lift key, "
                          "kit sources and dependencies, compiler and tool versions, flags"),
    ("archive", "reads", "<game>/filesystem, patch and the archives they list, <kit>/tools/recomp/data, "
                         "<kit>/tools/bfstool"),
    ("archive", "writes", "<work>/archive/fo2recomp/fo2recomp.bfs, <work>/tmp, <work>/state/archive.json; key: the "
                          "lists, the archives' sizes and times, the script, the pad icons, the packer"),
    ("install", "reads", "the executable, <work>/archive, <kit>/deps (libraries), <kit>/LICENSES.txt, the game's file "
                         "list (to link it)"),
    ("install", "writes", "<out>/{fo2.x86_64|FlatOut2.exe, lib/ or the DLLs, fo2recomp/fo2recomp.bfs, "
                          "LICENSES.txt, fo2build-install.json, gamedata/ (hard links to the game's files, a copy where linking is "
                          "impossible, and an own Savegame/)}"),
)


def dry_run(progress, platform):
    progress.emit("plan", None, f"kit platform {platform}; stages {', '.join(STAGES)}; the game folder is never written")
    for stage, verb, text in DRY_RUN:
        progress.emit(stage, None, f"{verb}: {text}")
    progress.emit("plan", 100, "dry run: nothing was read or written")


class Lock:
    """One builder per work folder: a lock file with the process ID, taken over when that process is gone."""

    def __init__(self, path):
        self.path = Path(path)

    def __enter__(self):
        self.path.parent.mkdir(parents=True, exist_ok=True)
        for _ in range(2):
            try:
                descriptor = os.open(self.path, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
            except FileExistsError:
                owner = self.owner()
                if owner and owner != os.getpid() and alive(owner):
                    raise BuildError(f"Another fo2build (process {owner}) is using this work folder") from None
                self.path.unlink(missing_ok=True)
                continue
            with os.fdopen(descriptor, "w") as stream:
                stream.write(str(os.getpid()))
            return self
        raise BuildError(f"Cannot take the lock {self.path}")

    def owner(self):
        try:
            return int(self.path.read_text())
        except (OSError, ValueError):
            return None

    def __exit__(self, *exc):
        self.path.unlink(missing_ok=True)


def alive(pid):
    if os.name != "posix":
        return _alive_windows(pid)
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except OSError:
        return True
    return True


def _alive_windows(pid):
    """os.kill(pid, 0) would TERMINATE the process on Windows (any signal but Ctrl+C/Break does): ask instead."""
    import ctypes
    from ctypes import wintypes
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.OpenProcess(0x1000, False, pid)   # PROCESS_QUERY_LIMITED_INFORMATION
    if not handle:
        return ctypes.get_last_error() == 5           # access denied: it exists
    try:
        code = wintypes.DWORD()
        return bool(kernel.GetExitCodeProcess(handle, ctypes.byref(code))) and code.value == 259   # STILL_ACTIVE
    finally:
        kernel.CloseHandle(handle)


def parse(argv):
    parser = argparse.ArgumentParser(description="Build the recompiled FlatOut 2 from a release kit and your game.")
    parser.add_argument("--game", type=Path, help="folder with FlatOut2.exe, d3dx9_30.dll and the archives")
    parser.add_argument("--out", type=Path, help="install folder for the finished game")
    parser.add_argument("--work", type=Path, help="working folder (default: <kit>/work); game-derived files live here")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4, help="parallel compile jobs")
    parser.add_argument("--dry-run", action="store_true", help="list the stages and what each reads and writes")
    parser.add_argument("--check-game", action="store_true", help="validate the game folder and stop")
    parser.add_argument("--stop-file", type=Path, help="for launchers: stop at once (exit 130) when this file exists, "
                        "now or later; the builder never deletes it")
    parser.add_argument("--stop-after", choices=("lift",), help="developer option: validate the game and run only the lift")
    args = parser.parse_args(argv)
    if args.stop_after == "lift":
        for flag, given in (("--dry-run", args.dry_run), ("--check-game", args.check_game), ("--out", args.out)):
            if given:
                parser.error(f"--stop-after lift cannot be combined with {flag}")
    if args.dry_run:
        return args
    if not args.game:
        parser.error("--game is required")
    if not args.check_game and not args.stop_after and not args.out:
        parser.error("--out is required")
    if args.jobs < 1:
        parser.error("--jobs must be at least 1")
    return args


def run(argv, progress=None):
    args = parse(argv)
    progress = progress or Progress()
    if args.dry_run:
        dry_run(progress, detect_platform(KIT))
        return 0
    game = args.game.resolve()
    work = (args.work or KIT / "work").resolve()
    out = args.out.resolve() if args.out else None
    ctx = Context(KIT, game, out, work, args.jobs, progress, args.stop_file)
    ctx.check_stop()    # a launcher's stop file that exists at the start: nothing is touched
    progress.emit("validate", 0, f"checking {game}")
    check_paths(game, out, work)
    bfstool = ctx.bfstool if ctx.bfstool.is_file() else None
    game_files = check_game(game, bfstool, ctx.tool("tools/recomp/data/make_recomp_archive.py"), stop=ctx.check_stop)
    ctx.check_stop()
    progress.emit("validate", 100, f"FlatOut2.exe 2.1.0.9, {len(game_files['archives'])} archive(s), "
                                    f"{DLL_NAME} present")
    if args.check_game:
        return 0
    lift_only = args.stop_after == "lift"
    if not lift_only:
        for tool in (ctx.cmake, ctx.ninja, ctx.bfstool):
            if not tool.is_file():
                raise BuildError(f"This is not a complete kit: {tool} is missing")
    started = time.monotonic()
    with Lock(work / "state/lock"):
        lift = run_lift(ctx, game_files)
        if lift_only:
            progress.emit("done", 100, "lift complete; the archive stage was not validated")
            return 0
        ctx.check_stop()
        compile_key_value, binary = run_compile(ctx, lift)
        ctx.check_stop()
        archive_key_value, archive = run_archive(ctx, game_files)
        ctx.check_stop()
        run_install(ctx, binary, archive, {"lift": lift, "compile": compile_key_value, "archive": archive_key_value})
    progress.emit("done", 100, f"finished in {int(time.monotonic() - started)} s; run {ctx.out / binary.name}")
    return 0


def _terminate(signum, frame):
    raise KeyboardInterrupt


def main(argv=None, progress=None):
    if argv is None and len(sys.argv) > 2 and sys.argv[1] == "--supervise":
        return supervise(sys.argv[2:])
    progress = progress or Progress()
    try:
        signal.signal(signal.SIGTERM, _terminate)   # a launcher's stop request ends the tools too
    except (ValueError, OSError):
        pass                                        # not in the main thread
    try:
        return run(sys.argv[1:] if argv is None else argv, progress)
    except BuildError as error:
        progress.emit("failed", None, str(error).splitlines()[0])
        print(f"fo2build: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        progress.emit("failed", None, "interrupted; run again to resume")
        return 130


if __name__ == "__main__":
    sys.exit(main())
