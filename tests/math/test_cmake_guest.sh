#!/usr/bin/env bash
# Build synthetic generated units, including a DLL unit and a replaced function.
set -euo pipefail
project=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
root="$tmp/guest project"
gen="$root/build/gen"
tools="$root/tools/recomp"
mkdir -p "$gen" "$tools" "$root/cmake/guest"
cp "$project/cmake/AdapterRegistry.cmake" "$root/cmake/"
cp "$project/cmake/guest/CMakeLists.txt" "$root/cmake/guest/"
cp "$project/tools/recomp/readable_guest.py" "$tools/"
echo 'readable_targets=(sub_00000001)' > "$tools/readable_targets.sh"
echo '#define VALUE 1' > "$gen/value.h"
cat > "$gen/recomp_0001.c" <<'C'
#include "value.h"
void sub_00000001(void) {
}
int first(void) { return VALUE + OFFSET; }
C
echo 'int second;' > "$gen/recomp_0002.c"
echo 'int dll;' > "$gen/d3dx_recomp_0001.c"

CC=$1
platform=$2
PYTHON=$3
OPT=-O1
JOBS=2
guest_flags=("-I$gen" -DOFFSET=1)
guest_objects=()
build_guest() {
    source "$project/tools/recomp/cmake-guest.sh" "$platform"
    for object in "${guest_objects[@]}"; do
        [[ -s $object ]]
    done
    stat -c '%n %y' "${guest_objects[@]}" > "$tmp/objects"
}
build_guest
[[ ${#guest_objects[@]} == 3 ]]
grep -F '/readable/recomp_0001.c.' "$tmp/objects"
cp "$tmp/objects" "$tmp/first"
build_guest
cmp "$tmp/first" "$tmp/objects"

# A changed header rebuilds only its consumer. Compiler flags affect all units.
echo '#define VALUE 2' > "$gen/value.h"
build_guest
[[ $(grep -Fxc -f "$tmp/first" "$tmp/objects") == 2 ]]
grep -Fxv -f "$tmp/first" "$tmp/objects" | grep -F '/readable/recomp_0001.c.'
cp "$tmp/objects" "$tmp/first"
guest_flags=("-I$gen" -DOFFSET=2)
build_guest
if grep -Fxf "$tmp/first" "$tmp/objects"; then exit 1; fi

# A new lift can move an adapter or stop generating a unit altogether.
mv "$gen/recomp_0001.c" "$gen/recomp_0003.c"
rm "$gen/recomp_0002.c"
build_guest
[[ ${#guest_objects[@]} == 2 ]]
grep -F '/readable/recomp_0003.c.' "$tmp/objects"
grep -F '/d3dx_recomp_0001.c.' "$tmp/objects"
