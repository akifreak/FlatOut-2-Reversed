#!/usr/bin/env bash
# Game-free checks of an unpacked win-x64 kit under Wine (a throw-away WINEPREFIX under /tmp/opencode).
#
#   tools/release/wine_kit_test.sh <unpacked kit> [--keep]
#
# What it checks, once from the kit's own path and once from a copy (hard links when possible) whose path has
# spaces and a non-ASCII character:
#   python    the kit's tools/python/python.exe -I imports capstone and pefile FROM THE KIT and capstone
#             disassembles a synthetic buffer (its DLL loads)
#   builder   fo2build.py --dry-run; --check-game on an empty folder and on a folder with a wrong FlatOut2.exe
#             (exit code 1 and the right message each); the cancellation tests (Job Object) with the kit's Python
#   toolchain the kit's CMake + Ninja + llvm-mingw, selected explicitly (C, C++ and resource compiler, make
#             program): configure, build and run a hello C and C++ project (with a resource)
#   driver    tools/release/kit_selftest.py <kit>, when the kit carries it (package W2's portable driver)
# It needs no game. The kit may be a test kit (build/wine-kit); it is never an artifact. Exit code 0 only if
# every check passed.
set -u

kit_arg=${1:?usage: wine_kit_test.sh <unpacked kit> [--keep]}
keep=0
[[ ${2:-} == --keep ]] && keep=1
command -v wine >/dev/null || { echo "wine is required" >&2; exit 2; }
kit=$(realpath "$kit_arg")
[[ -f $kit/tools/python/python.exe && -f $kit/tools/release/fo2build.py ]] \
    || { echo "not a win-x64 kit: $kit" >&2; exit 2; }

repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
base=/tmp/opencode
mkdir -p "$base"
scratch=$(mktemp -d "$base/wine-kit-test.XXXXXX")
export WINEPREFIX=$scratch/prefix WINEDEBUG=-all WINEARCH=win64 WINEDLLOVERRIDES="mscoree,mshtml=d"
fail=0
variant=
cleanup() {
    [[ -n $variant ]] && rm -rf -- "$variant"
    ((keep)) || { wineserver -k >/dev/null 2>&1; rm -rf -- "$scratch"; }
}
trap cleanup EXIT

pass() { echo "PASS  $*"; }
bad() { echo "FAIL  $*"; fail=1; }
quiet() { grep -v -e 'radv is not a conformant' -e '^$' || true; }
win() { winepath -w "$1" 2>/dev/null | tr -d '\r'; }
# the same with forward slashes: what CMake options need (a backslash is an escape in CMake's strings)
fwd() { win "$1" | tr '\\' '/'; }

wine wineboot -i >/dev/null 2>&1

# check <name> <expected exit code> <expected text or ""> <command...>: the output goes to $scratch/out
check() {
    local name=$1 want=$2 text=$3
    shift 3
    "$@" >"$scratch/out" 2>&1
    local code=$?
    sed -i -e '/radv is not a conformant/d' -e 's/\r$//' "$scratch/out"
    if [[ $code -ne $want ]]; then
        bad "$name (exit $code, wanted $want)"; sed 's/^/      /' "$scratch/out" | tail -15
    elif [[ -n $text ]] && ! grep -a -q -F -- "$text" "$scratch/out"; then
        bad "$name (output lacks: $text)"; sed 's/^/      /' "$scratch/out" | tail -15
    else
        pass "$name"
    fi
}

run_kit() {
    local k=$1 label=$2
    local py=$k/tools/python/python.exe
    local pyw
    pyw=$(win "$k")
    echo "=== $label: $k"

    # -- python ---------------------------------------------------------------------------------------------
    check "$label: python imports capstone and pefile from the kit" 0 "" \
        wine "$py" -I -c "
import sys, capstone, pefile
for m in (capstone, pefile):
    print(m.__name__, m.__file__)
    assert m.__file__.lower().startswith(sys.prefix.lower()), 'not from the kit: ' + m.__file__
"
    grep -a -E '^(capstone|pefile) ' "$scratch/out" | sed 's/^/      /'
    check "$label: capstone disassembles a buffer" 0 "push ebp" \
        wine "$py" -I -c "
import capstone
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
for i in md.disasm(b'\x55\x89\xe5\x31\xc0\xc3', 0x1000): print(i.mnemonic, i.op_str)
"

    # -- builder --------------------------------------------------------------------------------------------
    check "$label: fo2build --dry-run" 0 "dry run: nothing was read or written" \
        wine "$py" -I "$k/tools/release/fo2build.py" --dry-run
    local empty=$scratch/game-empty wrong=$scratch/game-wrong
    rm -rf "$empty" "$wrong"
    mkdir -p "$empty" "$wrong"
    printf 'not the game' >"$wrong/FlatOut2.exe"
    printf 'x' >"$wrong/d3dx9_30.dll"
    check "$label: --check-game on an empty folder" 1 "The game folder is incomplete" \
        wine "$py" -I "$k/tools/release/fo2build.py" --game "$(win "$empty")" --check-game
    check "$label: --check-game on a wrong FlatOut2.exe" 1 "Wrong version of FlatOut2.exe" \
        wine "$py" -I "$k/tools/release/fo2build.py" --game "$(win "$wrong")" --check-game
    check "$label: --check-game on a missing folder" 1 "does not exist" \
        wine "$py" -I "$k/tools/release/fo2build.py" --game "$(win "$scratch")\\nope" --check-game
    # the builder's cancellation and Windows helper tests, run with the kit's Python against this checkout's builder:
    # a Job Object must end a tool's whole process tree
    check "$label: cancellation reaches the process tree (Job Object)" 0 "OK" \
        wine "$py" -I -c "
import sys, unittest
sys.path.insert(0, sys.argv[1])
suite = unittest.defaultTestLoader.loadTestsFromName('tools.release.tests.test_cancel')
result = unittest.TextTestRunner(verbosity=2).run(suite)
sys.exit(not result.wasSuccessful())" "$(win "$repo")"

    # -- toolchain ------------------------------------------------------------------------------------------
    local mingw=$k/tools/llvm-mingw/bin
    local cmake=$k/tools/cmake/bin/cmake.exe ninja=$k/tools/ninja/ninja.exe
    local src=$scratch/hello-src obj=$scratch/hello-obj
    rm -rf "$src" "$obj"
    mkdir -p "$src"
    cat >"$src/CMakeLists.txt" <<'EOF'
cmake_minimum_required(VERSION 3.20)
project(hello C CXX RC)
add_executable(hello_c hello.c res.rc)
add_executable(hello_cpp hello.cpp)
EOF
    printf '#include <stdio.h>\nint main(void){puts("hello from C");return 0;}\n' >"$src/hello.c"
    printf '#include <iostream>\n#include <string>\nint main(){std::string s="hello from C++";std::cout<<s<<"\\n";return 0;}\n' >"$src/hello.cpp"
    printf 'STRINGTABLE\nBEGIN\n  1, "fo2"\nEND\n' >"$src/res.rc"
    check "$label: cmake configure (explicit compilers, rc, ninja)" 0 "Build files have been written" \
        wine "$cmake" -S "$(win "$src")" -B "$(win "$obj")" -G Ninja \
        "-DCMAKE_MAKE_PROGRAM=$(fwd "$ninja")" \
        "-DCMAKE_C_COMPILER=$(fwd "$mingw/x86_64-w64-mingw32-clang.exe")" \
        "-DCMAKE_CXX_COMPILER=$(fwd "$mingw/x86_64-w64-mingw32-clang++.exe")" \
        "-DCMAKE_RC_COMPILER=$(fwd "$mingw/x86_64-w64-mingw32-windres.exe")" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXE_LINKER_FLAGS=-static   # as HostLink.cmake: libc++ and libunwind are static
    check "$label: cmake --build" 0 "" wine "$cmake" --build "$(win "$obj")" --parallel 2
    check "$label: hello C runs" 0 "hello from C" wine "$obj/hello_c.exe"
    check "$label: hello C++ runs" 0 "hello from C++" wine "$obj/hello_cpp.exe"
    check "$label: no ninja/compiler left over" 0 "" bash -c '! pgrep -f "[n]inja.exe|[c]lang.*exe" >/dev/null'

    # -- W2's portable driver, when present --------------------------------------------------------------------
    if [[ -f $k/tools/release/kit_selftest.py ]]; then
        check "$label: kit_selftest.py" 0 "" wine "$py" -I "$k/tools/release/kit_selftest.py" "$pyw"
    fi
}

run_kit "$kit" plain

variant="$(dirname "$kit")/fo2 kit ünï $$"
if cp -al "$kit" "$variant" 2>/dev/null || { rm -rf "$variant"; cp -a "$kit" "$variant"; }; then
    run_kit "$variant" "spaces+unicode"
else
    bad "could not copy the kit to a path with spaces and a non-ASCII character"
fi

echo
if ((fail)); then echo "wine_kit_test: FAILED"; exit 1; fi
echo "wine_kit_test: all checks passed"
