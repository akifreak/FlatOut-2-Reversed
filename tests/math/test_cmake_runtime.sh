#!/usr/bin/env bash
# Compile small stand-ins for the patched runtime without submodules or game data.
set -euo pipefail
project=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
root="$tmp/host project"
rt="$root/build/src/runtime"
tools="$root/tools/recomp"
sdl="$root/SDL"
mkdir -p "$rt"/{host,guest,native} "$tools"/{dxvk,win64} "$root"/{cmake,src/math,build/include}
cp "$project/CMakeLists.txt" "$root/"
cp "$project/cmake/Runtime.cmake" "$root/cmake/"
echo 'int readable;' > "$root/src/math/example.c"
echo 'int adapter;' > "$tools/example_guest.c"
echo '#define TEST_PROFILE 1' > "$root/build/include/fo2_exe_profile.h"
cat > "$rt/host/main.cpp" <<'CPP'
#include "fo2_exe_profile.h"
#include <SDL3/SDL.h>
static_assert(__cplusplus >= 201703L && TEST_PROFILE && TEST_SDL);
#if !defined(RECOMP_TLS_STRUCT) || !defined(RECOMP_X87_WINDOW) || !defined(NFS_DXVK)
#error Missing runtime definitions
#endif
#if defined(_WIN32) && !defined(TEST_COMPAT)
#error Missing Windows compatibility header
#endif
CPP
touch "$rt"/guest/{guest_runtime,d3d9_bridge}.cpp "$rt/native/as2_native.c"
touch "$tools"/dxvk/{dxvk_host,texture_pack}.cpp
mkdir -p "$root/external/imgui/backends"
touch "$root/external/imgui"/{imgui.h,imgui{,_draw,_tables,_widgets}.cpp,backends/imgui_impl_dx9.cpp}
echo '#include <imgui.h>' > "$tools/dxvk/perf_overlay.cpp"
cat > "$rt/native/fo2_video.c" <<'C'
#include <libavcodec/avcodec.h>
#ifndef _WIN32
const char *library_directory = FO2_FFMPEG_LIBDIR;
#endif
C

if [[ $2 == win64 ]]; then
    count=16
    mkdir -p "$sdl/include/SDL3"
    echo '#define TEST_SDL 1' > "$sdl/include/SDL3/SDL.h"
    echo '#define TEST_COMPAT 1' > "$tools/win64/win64_compat.h"
    printf '#ifdef TEST_COMPAT\n#error Shim included itself\n#endif\n' > "$tools/win64/win64_compat.c"
else
    count=15
    export PKG_CONFIG_PATH="$tmp"
    mkdir -p "$tmp/include/SDL3"
    echo '#define TEST_SDL 1' > "$tmp/include/SDL3/SDL.h"
    printf 'Name: sdl3\nVersion: 3.0\nDescription: test\nCflags: -I%s/include\n' "$tmp" > "$tmp/sdl3.pc"
fi
mkdir -p "$root/build/ffmpeg/$2/include/libavcodec"
touch "$root/build/ffmpeg/$2/include/libavcodec/avcodec.h"

build_runtime() {
    local CC=$1 CXX=$3 JOBS=2 opt=(-O2 -g -DNDEBUG) host_objects=() object
    source "$project/tools/recomp/cmake-host.sh" "$2" runtime
    [[ ${#host_objects[@]} == "$count" ]]
    for object in "${host_objects[@]}"; do
        [[ -s $object ]]
    done
    stat -c '%n %y' "${host_objects[@]}" > "$tmp/objects"
}
build_runtime "$@"
cp "$tmp/objects" "$tmp/before"
echo '#define TEST_PROFILE 2' > "$root/build/include/fo2_exe_profile.h"
build_runtime "$@"
[[ $(grep -Fxc -f "$tmp/before" "$tmp/objects") == $((count - 1)) ]]
grep -Fxv -f "$tmp/before" "$tmp/objects" | grep -F '/host/main.cpp.'

# A local guest object calls a wrapped symbol that only the adapter defines.
# Empty import libraries keep this independent of SDL, DXVK and game files.
cp "$project"/cmake/{AdapterRegistry,HostLink}.cmake "$root/cmake/"
echo 'readable_targets=(sub_00000001)' > "$tools/readable_targets.sh"
echo 'int __wrap_sub_00000001(void) { return 0; }' > "$tools/example_guest.c"
echo 'extern "C" int guest(); int main() { return guest(); }' >> "$rt/host/main.cpp"
guest_objects=("$root/guest input.o")
echo 'extern int sub_00000001(void); int guest(void) { return sub_00000001(); }' |
    "$1" -x c -c -o "${guest_objects[0]}" -
if [[ $2 == win64 ]]; then
    output=$root/FlatOut2.exe
    mkdir -p "$sdl/lib"
    ar rcs "$sdl/lib/libSDL3.dll.a"
else
    output=$root/fo2.x86_64
    lib=$root/build/dxvk/linux-install/lib
    mkdir -p "$lib"
    "$1" -shared -x c /dev/null -o "$lib/libdxvk_d3d9.so"
fi

link_host() {
    local CC=$1 CXX=$3 JOBS=2 opt=(-O2 -g -DNDEBUG)
    source "$project/tools/recomp/cmake-host.sh" "$2" runtime "$output"
}
link_host "$@"
[[ -s $output ]]
if [[ $2 == linux ]]; then "$output"; fi
mtime=$(stat -c %y "$output")
link_host "$@"
[[ $(stat -c %y "$output") == "$mtime" ]]
# A previous shell build may have overwritten the output.
printf 'other build' > "$output"
link_host "$@"
cmp "$output" "$root/build/cmake/host-$2/${output##*/}"
