#!/usr/bin/env bash
# Build SDL3 from the pinned source tarball (tools/release/sdl3.pin) and install it into <prefix>.
#   build_sdl3.sh <linux|windows> <prefix> <scratch directory>
# Fails closed: a tarball whose SHA-256 differs from the pin is never unpacked. For `windows` the llvm-mingw
# toolchain's root must be in $MINGW (see fetch_llvm_mingw.sh), the same compiler stage_deps.sh uses for the kit.
set -Eeuo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
target=${1:?linux or windows}
prefix=${2:?install prefix}
scratch=${3:?scratch directory}
pin=$root/tools/release/sdl3.pin

version=$(sed -n 's/^SDL3_VERSION=\([0-9][0-9.]*\)[[:space:]]*$/\1/p' "$pin")
sha256=$(sed -n 's/^SDL3_SHA256=\([0-9a-f]\{64\}\)[[:space:]]*$/\1/p' "$pin")
if [[ -z $version || -z $sha256 ]]; then
    echo "tools/release/sdl3.pin lacks a valid SDL3_VERSION or SDL3_SHA256" >&2
    exit 1
fi

mkdir -p "$scratch" "$prefix"
name=SDL3-$version
tarball=$scratch/$name.tar.gz
curl --fail --silent --show-error --location --retry 3 \
    "https://github.com/libsdl-org/SDL/releases/download/release-$version/$name.tar.gz" -o "$tarball"
if ! printf '%s  %s\n' "$sha256" "$tarball" | sha256sum --check --status; then
    echo "$name.tar.gz does not match the SHA-256 in tools/release/sdl3.pin; refusing to build it" >&2
    exit 1
fi
tar -xf "$tarball" -C "$scratch"

case $target in
    linux) compiler=() ;;
    windows)
        : "${MINGW:?MINGW must name the llvm-mingw root}"
        compiler=(-DCMAKE_SYSTEM_NAME=Windows
                  "-DCMAKE_C_COMPILER=$MINGW/bin/x86_64-w64-mingw32-clang"
                  "-DCMAKE_CXX_COMPILER=$MINGW/bin/x86_64-w64-mingw32-clang++"
                  "-DCMAKE_RC_COMPILER=$MINGW/bin/x86_64-w64-mingw32-windres") ;;
    *) echo "unknown target: $target" >&2; exit 2 ;;
esac
generator=()
if command -v ninja >/dev/null; then generator=(-G Ninja); fi

cmake -S "$scratch/$name" -B "$scratch/obj-$target" "${generator[@]}" "${compiler[@]}" \
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=$prefix" -DCMAKE_INSTALL_LIBDIR=lib \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
cmake --build "$scratch/obj-$target" --parallel
cmake --install "$scratch/obj-$target"
echo "SDL3 $version ($target) installed in $prefix"
