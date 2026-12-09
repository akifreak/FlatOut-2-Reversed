#!/usr/bin/env bash
# A minimal FFmpeg for the game's videos: only the VP3 decoder (the menus' On2 VP3.1 AVI streams), as shared
# libraries (LGPL: the libraries stay separate files, the player can swap them). The game's own code never
# parses the AVI, so no demuxer, no swscale, nothing else is built.
#   tools/recomp/build-ffmpeg.sh [linux|win64]      (default: linux)
# linux: build/ffmpeg/linux/lib/libavcodec.so.62, libavutil.so.60 (+ headers in build/ffmpeg/linux/include)
# win64: llvm-mingw cross build -> build/ffmpeg/win64/bin/avcodec-62.dll, avutil-60.dll (+ headers)
# The source tarball is downloaded once into build/deps and checked against the checksum below.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/tools/recomp/win64/windows-host.sh"   # Git Bash on Windows: Windows paths, local toolchain
target=${1:-linux}
ver=8.1.4
sha=8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac
deps=$root/build/deps
src=$deps/ffmpeg-$ver
if [[ ! -f $src/configure ]]; then
    mkdir -p "$deps/ffmpeg-dl"
    tgz=$deps/ffmpeg-dl/ffmpeg-$ver.tar.xz
    [[ -f $tgz ]] || curl -sSLf -o "$tgz" "https://ffmpeg.org/releases/ffmpeg-$ver.tar.xz"
    echo "$sha  $tgz" | sha256sum -c --quiet - || { echo "ffmpeg-$ver.tar.xz: checksum mismatch" >&2; exit 1; }
    tar xf "$tgz" -C "$deps"
fi
common=(--disable-everything --enable-decoder=vp3 --disable-programs --disable-doc --disable-avformat --disable-avfilter
        --disable-avdevice --disable-swscale --disable-swresample --disable-network --disable-autodetect
        --disable-debug --enable-shared --disable-static --disable-asm)
out=$root/build/ffmpeg/$target
case $target in
    linux)
        mkdir -p "$out/obj"; cd "$out/obj"
        "$src/configure" "${common[@]}" --cc=${CC:-clang} --prefix="$out" > "$out/configure.log" ;;
    win64)
        export PATH=${MINGW:-/opt/llvm-mingw}/bin:$PATH
        mkdir -p "$out/obj"; cd "$out/obj"
        "$src/configure" "${common[@]}" --enable-cross-compile --target-os=mingw32 --arch=x86_64 \
            --cross-prefix=x86_64-w64-mingw32- --cc=x86_64-w64-mingw32-clang --prefix="$out" --bindir="$out/bin" \
            > "$out/configure.log" ;;
    *) echo "usage: $0 [linux|win64]" >&2; exit 2 ;;
esac
make -j"$(nproc)" > "$out/build.log" 2>&1
make install >> "$out/build.log" 2>&1
echo "FFmpeg $ver ($target): $out"
