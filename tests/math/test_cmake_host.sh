#!/usr/bin/env bash
# Exercise the shell-to-CMake handoff without a lift or any runtime headers.
set -euo pipefail
project=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
root="$tmp/test project"
mkdir -p "$root/src/"{math,physics} "$root/tools/recomp"
cp "$project/CMakeLists.txt" "$root/"
echo 'int math_value;' > "$root/src/math/shared.c"
echo 'int physics_value;' > "$root/src/physics/shared.c"
echo 'int adapter;' > "$root/tools/recomp/example_guest.c"

build_inputs() {
    local CC=$1 JOBS=2 FO2_CMAKE=1 opt=(-O2 -g -DNDEBUG)
    local object
    source "$project/tools/recomp/readable.sh" "$2"
    [[ ${#readable_objects[@]} == "$3" ]]
    for object in "${readable_objects[@]}"; do
        [[ -s $object ]]
    done
    stat -c '%n %y' "${readable_objects[@]}" > "$tmp/objects"
}

build_inputs "$1" "$2" 3
cp "$tmp/objects" "$tmp/first"
build_inputs "$1" "$2" 3
cmp "$tmp/first" "$tmp/objects"

# Editing a single module leaves the other module and adapter untouched.
echo 'int another_value;' >> "$root/src/math/shared.c"
build_inputs "$1" "$2" 3
grep -F '/math/shared.c.' "$tmp/objects" > "$tmp/changed"
if grep -Fxf "$tmp/changed" "$tmp/first"; then exit 1; fi
[[ $(grep -Fxc -f "$tmp/first" "$tmp/objects") == 2 ]]

# A deleted file can still have an object in Ninja's build tree.
rm "$root/src/physics/shared.c"
build_inputs "$1" "$2" 2
grep -F '/math/shared.c.' "$tmp/objects"
grep -F '/example_guest.c.' "$tmp/objects"
