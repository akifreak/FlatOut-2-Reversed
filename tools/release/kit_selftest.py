#!/usr/bin/env python3
"""Exercise an unpacked release kit without any game files."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


WINDOWS_PYTHON_TEST = r"""
from pathlib import Path
import sys

import capstone
import ordlookup
import pefile

python_dir = Path(sys.executable).resolve().parent
modules = {module.__name__: Path(module.__file__).resolve()
           for module in (capstone, pefile, ordlookup)}
for name, path in modules.items():
    if not path.is_relative_to(python_dir):
        raise RuntimeError(f"{name} loaded from outside the kit's Python directory: {path}")
decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
if [insn.mnemonic for insn in decoder.disasm(b"\x90\xc3", 0x1000)] != ["nop", "ret"]:
    raise RuntimeError("Capstone did not decode nop; ret")
with pefile.PE(sys.executable) as image:
    if image.FILE_HEADER.Machine != pefile.MACHINE_TYPE["IMAGE_FILE_MACHINE_AMD64"]:
        raise RuntimeError("pefile did not read an AMD64 PE header from python.exe")
print("; ".join(f"{name}.__file__={path}" for name, path in modules.items()))
"""

CANCEL_TEST = r"""
import sys
import unittest

sys.path.insert(0, sys.argv[1])
suite = unittest.defaultTestLoader.loadTestsFromName("tools.release.tests.test_cancel.StopFileTests")
result = unittest.TextTestRunner(stream=sys.stdout, verbosity=1).run(suite)
sys.exit(0 if result.wasSuccessful() else 1)
"""

HELLO_CMAKE = """\
cmake_minimum_required(VERSION 3.21)
project(KitHello LANGUAGES C CXX)
add_executable(hello_c hello.c)
add_executable(hello_cpp hello.cpp)
if(WIN32)
    enable_language(RC)
    target_sources(hello_c PRIVATE hello.rc)
endif()
"""


def check(label, command, *, cwd, env, exit_code=0, expected=None, show_output=False):
    result = subprocess.run(command, cwd=cwd, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, encoding="utf-8", errors="replace", timeout=300)
    if result.returncode != exit_code or (expected is not None and expected not in result.stdout):
        print(result.stdout, file=sys.stderr, end="")
        raise ValueError(f"{label}: exit {result.returncode} (expected {exit_code}); "
                         f"expected output: {expected!r}; command: {list(map(str, command))}")
    detail = f": {result.stdout.strip()}" if show_output else ""
    print(f"PASS {label}{detail}", flush=True)


def selftest(kit, work):
    windows = os.name == "nt"
    suffix = ".exe" if windows else ""
    python = kit / "tools/python/python.exe" if windows else sys.executable
    builder = [python, "-I", "-X", "utf8", kit / "tools/release/fo2build.py"]
    cmake = kit / "tools/cmake/bin" / f"cmake{suffix}"
    ninja = kit / "tools/ninja" / f"ninja{suffix}"
    env = dict(os.environ)
    if windows:
        mingw = kit / "tools/llvm-mingw/bin"
        clang = mingw / "x86_64-w64-mingw32-clang.exe"
        clangxx = mingw / "x86_64-w64-mingw32-clang++.exe"
        windres = mingw / "x86_64-w64-mingw32-windres.exe"
        rc = [f"-DCMAKE_RC_COMPILER={windres.as_posix()}"]
        env["PATH"] = str(mingw) + os.pathsep + env.get("PATH", "")
        check("embedded Python, Capstone disassembly and pefile PE parse",
              [python, "-I", "-X", "utf8", "-c", WINDOWS_PYTHON_TEST],
              cwd=kit, env=env, show_output=True)
    else:
        clang, clangxx = (shutil.which(name) for name in ("clang", "clang++"))
        if not clang or not clangxx:
            raise ValueError("system clang and clang++ are required")
        clang, clangxx = Path(clang), Path(clangxx)
        rc = []

    check("builder dry run", [*builder, "--dry-run"], cwd=kit, env=env,
          expected="[fo2build] plan 100 dry run:")
    empty_game = work / "empty game"
    empty_game.mkdir()
    check("builder rejects an empty game folder", [*builder, "--check-game", "--game", empty_game],
          cwd=kit, env=env, exit_code=1, expected="FlatOut2.exe is missing")

    wrong_game = work / "wrong game"
    wrong_game.mkdir()
    (wrong_game / "FlatOut2.exe").write_bytes(b"synthetic executable fixture\n")
    (wrong_game / "d3dx9_30.dll").write_bytes(b"synthetic nonempty DLL fixture\n")
    check("builder rejects the wrong executable", [*builder, "--check-game", "--game", wrong_game],
          cwd=kit, env=env, exit_code=1, expected="Wrong version of FlatOut2.exe")

    # cancelling a build (--stop-file) with the kit's own Python: on Windows this is the Job Object path
    repo = Path(__file__).resolve().parents[2]
    check("builder cancel (stop file, silent tool, partial line, grandchild)",
          [python, "-I", "-X", "utf8", "-c", CANCEL_TEST, repo], cwd=repo, env=env, expected="OK")

    configure = [cmake, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={ninja.as_posix()}",
                 f"-DCMAKE_C_COMPILER={clang.as_posix()}", f"-DCMAKE_CXX_COMPILER={clangxx.as_posix()}"]
    hello = work / "hello"
    hello.mkdir()
    (hello / "CMakeLists.txt").write_text(HELLO_CMAKE, encoding="utf-8")
    (hello / "hello.c").write_text('#include <stdio.h>\nint main(void) { puts("Hello C"); return 0; }\n',
                                  encoding="utf-8")
    (hello / "hello.cpp").write_text('#include <iostream>\nint main() { std::cout << "Hello C++\\n"; }\n',
                                    encoding="utf-8")
    if windows:
        (hello / "hello.rc").write_text("1 RCDATA BEGIN 42 END\n", encoding="utf-8")
    hello_build = work / "hello-obj"
    check("configure C and C++ hello project", [*configure, *rc, "-S", hello, "-B", hello_build], cwd=kit, env=env)
    check("build C and C++ hello project", [cmake, "--build", hello_build], cwd=kit, env=env)
    check("run C hello", [hello_build / f"hello_c{suffix}"], cwd=kit, env=env, expected="Hello C\n")
    check("run C++ hello", [hello_build / f"hello_cpp{suffix}"], cwd=kit, env=env, expected="Hello C++\n")

    readable_build = work / "readable-obj"
    check("configure standalone readable sources",
          [*configure, "-S", kit, "-B", readable_build, "-DFO2_BUILD_TESTS=OFF"], cwd=kit, env=env)
    check("build standalone readable sources", [cmake, "--build", readable_build, "--parallel", "4"], cwd=kit, env=env)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kit", type=Path, help="directory containing the unpacked kit")
    kit = parser.parse_args().kit.resolve()
    try:
        with tempfile.TemporaryDirectory(prefix=".selftest-", dir=kit) as directory:
            selftest(kit, Path(directory))
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        print(f"Kit self-test FAIL: {error}", file=sys.stderr)
        return 1
    print("Kit self-test PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
