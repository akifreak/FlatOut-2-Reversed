"""Shared paths, provenance and output helpers for the developer oracle."""

import ast
import ctypes
import hashlib
import importlib.metadata
import json
import os
from pathlib import Path
import platform
import subprocess
import sys

MAIN = Path("/home/lukas/Projekte/FlatOut2Recomp")
# The snapshot is big and must survive a reboot or a full tmpfs: FO2_ORACLE_REF / FO2_ORACLE_WORK move it to a real disk.
REF = Path(os.environ.get("FO2_ORACLE_REF", "/tmp/opencode/ref-r4"))
WORK = Path(os.environ.get("FO2_ORACLE_WORK", "/tmp/opencode/r4-work"))


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def write_json(path, value):
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n", encoding="ascii")
    temporary.replace(path)


def runtime_pins():
    import capstone
    import pefile

    if sys.platform == "win32":
        name = ctypes.create_unicode_buffer(32768)
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.GetModuleFileNameW.argtypes = (ctypes.c_void_p, ctypes.c_wchar_p, ctypes.c_uint)
        if not kernel.GetModuleFileNameW(capstone._cs._handle, name, len(name)):
            raise ctypes.WinError(ctypes.get_last_error())
        native = Path(name.value)
    else:
        class DlInfo(ctypes.Structure):
            _fields_ = [("name", ctypes.c_char_p), ("base", ctypes.c_void_p),
                        ("symbol", ctypes.c_char_p), ("address", ctypes.c_void_p)]

        dladdr = ctypes.CDLL(None).dladdr
        dladdr.argtypes = (ctypes.c_void_p, ctypes.POINTER(DlInfo))
        info = DlInfo()
        if not dladdr(capstone._cs.cs_version, ctypes.byref(info)):
            raise RuntimeError("Cannot identify the loaded capstone library")
        native = Path(os.fsdecode(info.name)).resolve(strict=True)
    return {
        "capstone": importlib.metadata.version("capstone"),
        "capstone_binding": capstone.__version__,
        "capstone_api": list(capstone.cs_version()),
        "capstone_native": native.name,
        "capstone_native_sha256": sha256(native),
        "pefile": pefile.__version__,
        "python": platform.python_version(),
    }


def git_head(path):
    return subprocess.check_output(["git", "-C", path, "rev-parse", "HEAD"], text=True).strip()


def source_pins(main, game):
    port = main / "external/flatout2-portmaster"
    pc = main / "build/pcrecomp"
    tools = main / "tools/recomp"
    paths = [
        *tools.glob("patches/**/*.patch"), *port.glob("config/**/*"),
        *port.glob("scripts/**/*.py"), *pc.glob("tools/**/*.py"),
        *(tools / name for name in ("hooks.txt", "skippable.txt", "lift-patches.txt",
                                    "dll_catalog.py", "lift_patches.py")),
    ]
    return {
        "commits": {
            "main": git_head(main),
            "portmaster": git_head(port),
            "pcrecomp_upstream": git_head(main / "external/pcrecomp"),
            "pcrecomp_patched": git_head(pc),
        },
        "files": {p.relative_to(main).as_posix(): sha256(p) for p in paths if p.is_file()},
        "game": {name: sha256(game / name) for name in ("FlatOut2.exe", "d3dx9_30.dll")},
        "runtime": runtime_pins(),
    }


def matches_running_oracle(recorded, main, game):
    """Unrelated commits may land while the frozen Python inputs stay identical."""
    current = source_pins(main, game)
    if "main" not in recorded.get("commits", {}):
        return False
    expected_main = recorded["commits"]["main"]
    builder = "tools/release/fo2build.py"
    original = subprocess.check_output(["git", "-C", main, "show", f"{expected_main}:{builder}"],
                                       stderr=subprocess.DEVNULL)
    current["commits"]["main"] = expected_main
    return current == recorded and lift_orchestration(original) == lift_orchestration((main / builder).read_bytes())


def lift_orchestration(source):
    """Only the builder code actually called by the isolated lift context."""
    names = {
        "EXE_NAME", "DLL_NAME", "DLL_BASE", "DLL_CATALOG_SCRIPT", "LIFT_STEPS", "LIFT_FUNCTIONS",
        "lift_layout", "lift_catalog_passes", "lift_exe_catalog", "lift_exe_lift",
        "lift_dll_catalog", "lift_dll_lift", "lift_lw", "lift_headers",
    }
    return [
        ast.dump(node)
        for node in ast.parse(source).body
        if (isinstance(node, ast.FunctionDef) and node.name in names)
        or (isinstance(node, ast.Assign) and any(isinstance(target, ast.Name) and target.id in names
                                                for target in node.targets))
    ]
