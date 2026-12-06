#!/usr/bin/env bash
# Build DXVK's Direct3D 9 from external/dxvk.
#   tools/recomp/build-dxvk.sh [linux|win64]      (default: linux)
# linux: native, SDL3 window system -> build/dxvk/linux-install/lib/libdxvk_d3d9.so
# win64: llvm-mingw cross build   -> build/dxvk/win64/src/{d3d9,dxgi}/{d3d9,dxgi}.dll
# Needs meson and ninja (the repo's .venv has them: .venv/bin/pip install meson ninja); win64 also llvm-mingw.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
target=${1:-linux}
export PATH=$root/.venv/bin:$PATH
src=$root/external/dxvk
[[ -f $src/meson.build ]] || { echo "external/dxvk is empty: git submodule update --init --recursive" >&2; exit 1; }
common=(--buildtype release --strip -Denable_d3d8=false -Denable_d3d10=false -Denable_d3d11=false --force-fallback-for=libdisplay-info)
case $target in
    linux)
        out=$root/build/dxvk/linux; inst=$root/build/dxvk/linux-install
        wsi=(-Dnative_glfw=disabled -Dnative_xcb=disabled -Dnative_wayland=disabled -Dnative_sdl2=disabled -Dnative_sdl3=enabled)
        if [[ -f $out/build.ninja ]]; then meson configure "${wsi[@]}" "$out" > /dev/null
        else CC=${CC:-clang} CXX=${CXX:-clang++} meson setup "${common[@]}" "${wsi[@]}" --prefix "$inst" --libdir lib "$out" "$src"; fi
        ninja -C "$out" install > "$root/build/dxvk/linux-build.log"
        echo "DXVK: $inst/lib/libdxvk_d3d9.so" ;;
    win64)
        export PATH=${MINGW:-/opt/llvm-mingw}/bin:$PATH
        out=$root/build/dxvk/win64
        [[ -f $out/build.ninja ]] || meson setup "${common[@]}" --cross-file "$root/tools/recomp/win64/llvm-mingw-x64.txt" \
            --prefix "$root/build/dxvk/win64-install" --libdir bin "$out" "$src"
        ninja -C "$out" > "$root/build/dxvk/win64-build.log"
        echo "DXVK: $out/src/d3d9/d3d9.dll, $out/src/dxgi/dxgi.dll" ;;
    *) echo "usage: $0 [linux|win64]" >&2; exit 2 ;;
esac
