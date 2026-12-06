#!/usr/bin/env bash
# Build DXVK's Direct3D 9 (native Linux, SDL2 window system) from external/dxvk into build/dxvk/linux-install.
#   tools/recomp/build-dxvk.sh
# Needs meson and ninja (the repo's .venv has them: .venv/bin/pip install meson ninja) and the SDL2 dev package.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
export PATH=$root/.venv/bin:$PATH
src=$root/external/dxvk
out=$root/build/dxvk/linux
inst=$root/build/dxvk/linux-install
[[ -f $src/meson.build ]] || { echo "external/dxvk is empty: git submodule update --init --recursive" >&2; exit 1; }
if [[ ! -f $out/build.ninja ]]; then
    CC=${CC:-clang} CXX=${CXX:-clang++} meson setup --buildtype release --strip \
        -Denable_d3d8=false -Denable_d3d10=false -Denable_d3d11=false \
        -Dnative_glfw=disabled -Dnative_xcb=disabled -Dnative_wayland=disabled -Dnative_sdl3=disabled -Dnative_sdl2=enabled \
        --force-fallback-for=libdisplay-info --prefix "$inst" --libdir lib "$out" "$src"
fi
ninja -C "$out" install > "$root/build/dxvk/build.log"
echo "DXVK: $inst/lib/libdxvk_d3d9.so"
