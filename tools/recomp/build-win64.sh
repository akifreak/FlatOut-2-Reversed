#!/usr/bin/env bash
# Cross-compile the lifted code and the runtime for 64-bit Windows with llvm-mingw (clang + lld, UCRT).
# Same sources as tools/recomp/build.sh; the POSIX parts of the runtime run on the shims in
# tools/recomp/win64 (sockets on Winsock, mmap on VirtualAlloc, dlopen on LoadLibrary, ...). Rendering is
# DXVK's Direct3D 9 on Vulkan (tools/recomp/build-dxvk.sh win64): d3d9.dll and dxgi.dll go beside the exe.
# Run tools/recomp/lift.sh first.
#
#   tools/recomp/build-win64.sh [guest|host|all]      (default: all)
#
# Env: MINGW (default /opt/llvm-mingw), JOBS (default nproc), ARCH_FLAGS (default -march=x86-64-v2),
#      OPT (default -O2), SDL2_VERSION (default 2.32.10; the MinGW dev package is downloaded once into
#      build/deps).
# Result: build/win64/FlatOut2/: FlatOut2.exe (SDL2 linked in) and DXVK's d3d9.dll and dxgi.dll. Copy the
# game's files into a folder named gamedata next to the exe (or start it from a directory that has one).
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
port=$root/external/flatout2-portmaster
pc=$root/build/pcrecomp
src=$root/build/src
rt=$src/runtime
sdk=$rt/sdk/include
rinc=$root/tools/recomp/include
w64=$root/tools/recomp/win64
gen=$root/build/gen
inc=$root/build/include
wb=$root/build/win64
gobj=$wb/guest-obj
hobj=$wb/host-obj
pkg=$wb/FlatOut2
what=${1:-all}

MINGW=${MINGW:-/opt/llvm-mingw}
export PATH=$MINGW/bin:$PATH
CC=x86_64-w64-mingw32-clang
CXX=x86_64-w64-mingw32-clang++
JOBS=${JOBS:-$(nproc)}
ARCH_FLAGS=${ARCH_FLAGS:--march=x86-64-v2}
OPT=${OPT:--O2}
SDL2_VERSION=${SDL2_VERSION:-2.32.10}
sdl=$root/build/deps/SDL2-$SDL2_VERSION/x86_64-w64-mingw32
export CC gobj

command -v $CC > /dev/null || { echo "no $CC: install llvm-mingw (MINGW=$MINGW)" >&2; exit 1; }
[[ -f $gen/nfs_lw.h && -f $inc/fo2_exe_profile.h ]] || { echo "no lift in build/: run tools/recomp/lift.sh" >&2; exit 1; }

# the patched runtime copy, shared with build.sh
stamp=$src/.patched
if [[ ! -f $stamp ]] || [[ -n $(find "$port/runtime" "$port/third_party" "$root/tools/recomp/patches" -newer "$stamp" -print -quit) ]]; then
    rm -rf "$src"; mkdir -p "$src"
    cp -a "$port/runtime" "$port/third_party" "$src/"
    for p in "$root"/tools/recomp/patches/*.patch; do patch -s -d "$src" -p1 < "$p"; done
    touch "$stamp"
fi

build_guest() {
    mkdir -p "$gobj"
    # build.sh's guest flags. Not used on COFF: -fno-pie and -ftls-model=local-exec (Windows TLS goes through
    # the TEB's slot array: three instructions at function entry). -mbig-obj: the large units pass 32k sections.
    guest_flags=($ARCH_FLAGS
        -DNFS_FIXED_GUEST_BASE=0x1000000000ULL -DRECOMP_TLS=__thread -DRECOMP_TLS_STRUCT
        -fno-math-errno -fno-stack-protector
        -w -fwrapv -fno-strict-aliasing -fexceptions -ffp-contract=off -g0
        -include "$rt/guest/arm64_guest.h"
        -DRECOMP_STRICT_ICALL -DRECOMP_LOCAL_REGS -DRECOMP_X87_WINDOW -DRECOMP_MEM_QUAL=
        -DNFS_X87_LOCAL -DNFS_X87_LW
        "-I$rinc" "-I$pc/runtime/recomp32" "-I$gen" -Wa,-mbig-obj)
    export GUEST_FLAGS="${guest_flags[*]@Q}" OPT
    find "$gen" -maxdepth 1 -name '*recomp_*.c' -printf '%s %p\n' | sort -rn | cut -d' ' -f2- |
    while read -r s; do
        o=$gobj/$(basename "${s%.c}").o
        [[ -f $o && $o -nt $s ]] || printf '%s\0' "$s"
    done | xargs -0 -r -P "$JOBS" -I{} bash -c '
        s=$1; base=$(basename "${s%.c}"); o=$gobj/$base.o
        eval "flags=($GUEST_FLAGS)"
        if "$CC" -c "$s" -o "$o.tmp" $OPT "${flags[@]}" 2> "$gobj/$base.log"; then
            mv -f "$o.tmp" "$o"; echo "  CC $base"
        else
            echo "  FAILED $base: $(head -5 "$gobj/$base.log")"; exit 255
        fi' _ {}
    echo "guest objects complete ($gobj)"
}

fetch_sdl() {
    [[ -f $sdl/lib/libSDL2.dll.a ]] && return
    mkdir -p "$root/build/deps"
    local tgz=$root/build/deps/SDL2-devel-$SDL2_VERSION-mingw.tar.gz
    curl -sSLf -o "$tgz" "https://github.com/libsdl-org/SDL/releases/download/release-$SDL2_VERSION/SDL2-devel-$SDL2_VERSION-mingw.tar.gz"
    tar xzf "$tgz" -C "$root/build/deps"
}

build_host() {
    fetch_sdl
    "$root/tools/recomp/build-dxvk.sh" win64
    rm -rf "$hobj"; mkdir -p "$hobj"   # whole host side every time: seconds, and no stale objects
    local opt=(-O2 -g -DNDEBUG -fno-strict-aliasing -ffp-contract=off -ffunction-sections $ARCH_FLAGS)
    # The POSIX shims first. MinGW's own windows.h and d3d9.h, not the dxvk "native" copies (they hide Win32).
    local compat=(-include "$w64/win64_compat.h" "-I$w64/compat")
    local sdlinc=("-I$sdl/include" "-I$sdl/include/SDL2")   # the headers of the SDL the exe links, not upstream's 2.0.20 copy
    local appinc=("-I$inc" "-I$rinc" "-I$sdk/dxvk" "-I$rt/host" "-I$rt/d3d9_gles" "-I$rt/guest"
        "-I$rt/native" "-I$sdk/recomp32" "-I$sdk/win32hle" "${sdlinc[@]}")
    local appdef=(-DRECOMP_TLS=__thread -DRECOMP_TLS_STRUCT -DNFS_PARALLEL_GUEST -DNFS_FIXED_GUEST_BASE=0x1000000000ULL
        -DNFS_R36S -DNFS_DXVK -DNFS_D3D9_BACKEND -DNFS_SDL_AUDIO -DRECOMP_STRICT_ICALL -DRECOMP_X87_WINDOW
        -DFO2_D3DX_LIFTED)

    local pids=() names=()
    unit() {   # <compiler> <source> <flags...>
        local cc=$1 s=$2; shift 2
        local name; name=$(basename "${s%.*}")
        ( "$cc" -c "$s" -o "$hobj/$name.o" "$@" 2> "$hobj/$name.log" ) &
        pids+=($!); names+=("$name")
    }
    unit "$CXX" "$root/tools/recomp/dxvk/dxvk_host.cpp" -std=c++17 "${opt[@]}" "${compat[@]}" "${appdef[@]}" "-I$rt/d3d9_gles" "${sdlinc[@]}"
    for s in host/main.cpp guest/guest_runtime.cpp guest/d3d9_bridge.cpp; do
        unit "$CXX" "$rt/$s" -std=c++17 "${opt[@]}" "${compat[@]}" "${appdef[@]}" "${appinc[@]}"
    done
    for s in native/as2_native.c native/fo2_video.c; do
        unit "$CC" "$rt/$s" "${opt[@]}" "${compat[@]}" "${appdef[@]}" "${appinc[@]}"
    done
    unit "$CC" "$w64/win64_compat.c" "${opt[@]}" -Wall "-I$w64/compat"
    local failed=0 i
    for i in "${!pids[@]}"; do
        if wait "${pids[$i]}"; then echo "  CC ${names[$i]}"
        else failed=$((failed + 1)); echo "  FAILED ${names[$i]}:"; grep -m15 'error:' "$hobj/${names[$i]}.log" | sed 's/^/    /'
        fi
    done
    (( failed == 0 )) || { echo "host: $failed failed"; exit 1; }

    # - image base below 4 GiB, no ASLR: the indirect-call cache (arm64_guest.h) keeps host function
    #   addresses in 32 bits, as the Linux build's -no-pie does. MinGW's default base is 0x140000000.
    # - 64 MiB main-thread stack, as the runtime gives its guest threads (Windows' default is 1 MiB).
    # - -static: SDL2 (its libSDL2.a), libc++, libunwind and winpthreads go into the exe, which needs no DLL
    #   beyond Windows' own. The system libraries after -lSDL2 are SDL's (sdl2.pc, Libs.private).
    mkdir -p "$pkg"
    "$CXX" -o "$pkg/FlatOut2.exe" $ARCH_FLAGS "$hobj"/*.o "$gobj"/*.o \
        -L"$sdl/lib" -lSDL2main -lSDL2 -lpthread -lws2_32 -liphlpapi \
        -lkernel32 -luser32 -lgdi32 -lwinmm -limm32 -lole32 -loleaut32 -lversion -luuid -ladvapi32 \
        -lsetupapi -lshell32 \
        -static -mconsole \
        -Wl,--image-base=0x10000000 -Wl,--disable-dynamicbase -Wl,--disable-high-entropy-va \
        -Wl,--stack,0x4000000
    rm -f "$pkg/SDL2.dll"
    cp -f "$root/build/dxvk/win64/src/d3d9/d3d9.dll" "$root/build/dxvk/win64/src/dxgi/dxgi.dll" "$pkg/"
    echo "built $pkg/FlatOut2.exe ($(stat -c %s "$pkg/FlatOut2.exe") bytes)"
}

case $what in
    guest) build_guest ;;
    host) build_host ;;
    all) build_guest; build_host ;;
    *) echo "usage: $0 [guest|host|all]" >&2; exit 2 ;;
esac
