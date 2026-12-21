#!/usr/bin/env bash
# Build a Linux executable that counts the game's calls into each readable function (FO2_CALL_COUNTS=<file> at run
# time, see cmake/CallCounts.cmake) next to the normal one: build/cmake/host-counts/fo2-counts.x86_64.
# Needs a finished tools/recomp/build.sh run (the guest objects and the prepared runtime).
#
#   tools/recomp/build-counts.sh
#   FO2_EXE=build/cmake/host-counts/fo2-counts.x86_64 tools/recomp/smoke.sh race
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
src=$root/build/cmake/host-linux
dir=$root/build/cmake/host-counts
[[ -f $src/guest-objects.txt && -f $src/CMakeCache.txt ]] || { echo "run tools/recomp/build.sh first" >&2; exit 1; }
cache() { sed -n "s/^$1:[A-Z]*=//p" "$src/CMakeCache.txt"; }
mkdir -p "$dir"
cp "$src/guest-objects.txt" "$dir/guest-objects.txt"
PATH=$root/.venv/bin:$PATH cmake -S "$root" -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_C_COMPILER="$(cache CMAKE_C_COMPILER)" -DCMAKE_CXX_COMPILER="$(cache CMAKE_CXX_COMPILER)" \
    "-DCMAKE_C_FLAGS_RELWITHDEBINFO=$(cache CMAKE_C_FLAGS_RELWITHDEBINFO)" \
    "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=$(cache CMAKE_CXX_FLAGS_RELWITHDEBINFO)" \
    -DFO2_LINK_HOST=ON -DFO2_BUILD_RUNTIME=ON -DFO2_BUILD_TESTS=OFF -DFO2_CALL_COUNTS=ON
PATH=$root/.venv/bin:$PATH cmake --build "$dir" --target fo2_game --parallel "$(nproc)"
cp "$dir/fo2.x86_64" "$dir/fo2-counts.x86_64"
echo "built $dir/fo2-counts.x86_64"
