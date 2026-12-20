#!/usr/bin/env bash
# Synthetic sources only. Run from any directory without a lift or submodules.
set -euo pipefail
export LC_ALL=C
tools=$(cd "$(dirname "$0")/../../tools/recomp" && pwd)
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
gen="$root/generated sources"
gobj="$root/guest objects"
hobj="$root/host objects"
mkdir -p "$gen" "$gobj" "$hobj" "$root/src/"{math,physics}

if source "$tools/guest-objects.sh" 2>/dev/null; then exit 1; fi
touch "$gen"/{recomp_0001,d3dx_recomp_dispatch}.c
touch "$gobj"/{recomp_0001,recomp_0002}.o
if source "$tools/guest-objects.sh" 2>/dev/null; then exit 1; fi
touch "$gobj/d3dx_recomp_dispatch.o"
source "$tools/guest-objects.sh"
[[ ${#guest_objects[@]} == 2 ]]
[[ ${guest_objects[0]} == "$gobj/d3dx_recomp_dispatch.o" ]]
[[ ${guest_objects[1]} == "$gobj/recomp_0001.o" ]]

# Files with the same basename must produce independent objects.
test_host_units() {
    source "$tools/host-units.sh"
    for subsystem in math physics; do
        echo "int $subsystem;" > "$root/src/$subsystem/solver.c"
        unit "$1" "$root/src/$subsystem/solver.c"
    done
    finish_units
    [[ -s $hobj/src-math-solver.o && -s $hobj/src-physics-solver.o ]]
}
test_host_units "$1"
