#!/usr/bin/env bash
# Compile the lifted code and the runtime natively for x86-64 Linux — a port of the upstream
# build_guest.ps1 / build_host.ps1 (aarch64 via zig) to the host clang. Run tools/recomp/lift.sh first.
#
#   tools/recomp/build.sh [guest|host|all]      (default: all)
#
# Rendering is DXVK's Direct3D 9 on Vulkan (tools/recomp/build-dxvk.sh builds it; this script does that
# first when it is missing). Upstream's D3D9 -> GLES layer is not built any more.
#
# Env: JOBS (default nproc), CC/CXX (default clang/clang++), ARCH_FLAGS (default -march=x86-64-v2),
#      OPT (default -O2), EXTRA_FLAGS (appended to the guest flags).
# Needs the SDL3 dev package (pkg-config) and a Vulkan 1.3 driver at run time.
# FO2_CMAKE=1 uses CMake and Ninja for incremental host builds.
# FO2_CMAKE=full also compiles the guest with Ninja in a separate object cache.
# Result: build/fo2.x86_64. Objects newer than their source are kept, so a rerun resumes.
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
port=$root/external/flatout2-portmaster
pc=$root/build/pcrecomp   # the patched lifter tree lift.sh sets up
# upstream's runtime is built from a patched copy (tools/recomp/patches), the submodule stays clean
src=$root/build/src
rt=$src/runtime
sdk=$rt/sdk/include
mojo=$src/third_party/mojoshader
# recomp_types.h / recomp_simd.h: upstream's copies are lost to its .gitignore, these are the NFSU2
# port's (see tools/recomp/include/README.md). First on every include path, ahead of pcrecomp's.
rinc=$root/tools/recomp/include
gen=$root/build/gen
inc=$root/build/include
gobj=$root/build/guest-obj
ffdir=$root/build/ffmpeg/linux
dxvkdir=$root/build/dxvk/linux-install
hobj=$root/build/host-obj
out=$root/build/fo2.x86_64
what=${1:-all}

JOBS=${JOBS:-$(nproc)}
CC=${CC:-clang}
CXX=${CXX:-clang++}
ARCH_FLAGS=${ARCH_FLAGS:--march=x86-64-v2}
OPT=${OPT:--O2}
export CC CXX gobj

[[ -f $gen/nfs_lw.h && -f $inc/fo2_exe_profile.h ]] || { echo "no lift in build/: run tools/recomp/lift.sh" >&2; exit 1; }

# fresh copy whenever the submodule or a patch is newer than the last one
stamp=$src/.patched
if [[ ! -f $stamp ]] || [[ -n $(find "$port/runtime" "$port/third_party" "$root/tools/recomp/patches" -newer "$stamp" -print -quit) ]]; then
    rm -rf "$src"; mkdir -p "$src"
    cp -a "$port/runtime" "$port/third_party" "$src/"
    for p in "$root"/tools/recomp/patches/*.patch; do patch -s -d "$src" -p1 < "$p"; done
    touch "$stamp"
fi

source "$root/tools/recomp/readable_targets.sh"

build_guest() {
    # upstream's flags minus the aarch64 target; the force-included arm64_guest.h is not arm-specific
    # (fixed guest base, rdtsc/cpuid, indirect-call cache)
    guest_flags=(-fno-pie $ARCH_FLAGS
        -DNFS_FIXED_GUEST_BASE=0x1000000000ULL -DRECOMP_TLS=__thread -DRECOMP_TLS_STRUCT
        -ftls-model=local-exec -fno-math-errno -fno-stack-protector
        -w -fwrapv -fno-strict-aliasing -fexceptions -ffp-contract=off -g0 -fvisibility=hidden
        -include "$rt/guest/arm64_guest.h"
        -DRECOMP_STRICT_ICALL -DRECOMP_LOCAL_REGS -DRECOMP_X87_WINDOW -DRECOMP_MEM_QUAL=
        -DNFS_X87_LOCAL -DNFS_X87_LW
        "-I$rinc" "-I$pc/runtime/recomp32" "-I$gen" ${EXTRA_FLAGS:-})
    if [[ ${FO2_CMAKE:-0} == full ]]; then
        source "$root/tools/recomp/cmake-guest.sh" linux
        return
    fi
    mkdir -p "$gobj"
    "${PYTHON:-python3}" -I "$root/tools/recomp/readable_guest.py" "$gen" "$gobj" "${readable_targets[@]}"
    export GUEST_FLAGS="${guest_flags[*]@Q}" OPT
    # biggest first, so the long ones start early; skip objects newer than their source
    find "$gen" -maxdepth 1 -name '*recomp_*.c' -printf '%s %p\n' | sort -rn | cut -d' ' -f2- |
    while read -r src; do
        o=$gobj/$(basename "${src%.c}").o
        input=$src
        if [[ -f $gobj/readable/${src##*/} ]]; then
            input=$gobj/readable/${src##*/}
        fi
        # The guest access types and x87 annotations affect every unit.
        if [[ -f $o && $o -nt $rinc/recomp_types.h && $o -nt $rinc/recomp_simd.h &&
              $o -nt $rt/guest/arm64_guest.h && $o -nt $gen/nfs_lw.h ]]; then
            [[ $what == host && $input == "$src" ]] && continue
            [[ $o -nt $input ]] && continue
        fi
        printf '%s\0' "$input"
    done | xargs -0 -r -P "$JOBS" -I{} bash -c '
        src=$1; base=$(basename "${src%.c}"); o=$gobj/$base.o
        eval "flags=($GUEST_FLAGS)"
        if "$CC" -c "$src" -o "$o.tmp" $OPT "${flags[@]}" 2> "$gobj/$base.log"; then
            mv -f "$o.tmp" "$o"; echo "  CC $base"
        else
            echo "  FAILED $base: $(head -5 "$gobj/$base.log")"; exit 255
        fi' _ {}
    echo "guest objects complete ($gobj)"
}

# The original host compiler path, also used without CMake installed.
build_shell_host() {
    rm -rf "$hobj"; mkdir -p "$hobj"   # the whole host side every time: seconds, and no stale objects
    # DXVK's own headers (the library's version) stand in for upstream's copy of the native ones
    local dx=$dxvkdir/include/dxvk
    local sdlinc=($(pkg-config --cflags sdl3))   # the system SDL3 (the runtime's own sdk/ copy is SDL 2.0.20)
    # build/include first: this lift's exe profile shadows the upstream copy in runtime/native
    local appinc=("-I$inc" "-I$rinc" "-I$sdk/dxvk" "-I$rt/host" "-I$rt/d3d9_gles" "-I$rt/guest"
        "-I$rt/native" "-I$sdk/recomp32" "-I$sdk/win32hle" "${sdlinc[@]}"
        -isystem "$dx" -isystem "$dx/windows" -isystem "$dx/directx")
    # NFS_R36S: upstream's render-thread configuration (queued D3D9 calls, shortcuts, frame limiter); NFS_DXVK
    # selects our window creation and glue (tools/recomp/dxvk/dxvk_host.cpp, patch 0004)
    local appdef=(-DRECOMP_TLS=__thread -DRECOMP_TLS_STRUCT -DNFS_PARALLEL_GUEST -DNFS_FIXED_GUEST_BASE=0x1000000000ULL
        -DNFS_R36S -DNFS_DXVK -DNFS_D3D9_BACKEND -DNFS_SDL_AUDIO -DRECOMP_STRICT_ICALL -DRECOMP_X87_WINDOW
        -DFO2_D3DX_LIFTED)

    source "$root/tools/recomp/host-units.sh"
    source "$root/tools/recomp/readable.sh"
    unit "$CXX" "$root/tools/recomp/dxvk/dxvk_host.cpp" -std=c++17 "${opt[@]}" "${appdef[@]}" "-I$rt/d3d9_gles" "${sdlinc[@]}" -isystem "$dx" -isystem "$dx/windows" -isystem "$dx/directx"
    # the performance overlay; its font is DXVK's HUD font (dxvk_hud_font.cpp)
    unit "$CXX" "$root/tools/recomp/dxvk/perf_overlay.cpp" -std=c++17 "${opt[@]}" "${appdef[@]}" "-I$root/external/dxvk/src/dxvk/hud" "${sdlinc[@]}" -isystem "$dx" -isystem "$dx/windows" -isystem "$dx/directx"
    # the HD texture pack (tools/recomp/upscale makes it)
    unit "$CXX" "$root/tools/recomp/dxvk/texture_pack.cpp" -std=c++17 "${opt[@]}" "${appdef[@]}" "${sdlinc[@]}" -isystem "$dx" -isystem "$dx/windows" -isystem "$dx/directx"
    for s in host/main.cpp guest/guest_runtime.cpp guest/d3d9_bridge.cpp; do
        unit "$CXX" "$rt/$s" -std=c++17 "${opt[@]}" "${appdef[@]}" "${appinc[@]}"
    done
    unit "$CC" "$rt/native/as2_native.c" "${opt[@]}" "${appdef[@]}" "${appinc[@]}"
    # the videos: FFmpeg's headers for the structs, the VP3-only libraries of build-ffmpeg.sh found at run time
    unit "$CC" "$rt/native/fo2_video.c" "${opt[@]}" "${appdef[@]}" "${appinc[@]}" "-I$ffdir/include" "-DFO2_FFMPEG_LIBDIR=\"$ffdir/lib\"" 
    finish_units
    host_objects=("$hobj"/*.o)
}

build_host() {
    [[ -f $dxvkdir/lib/libdxvk_d3d9.so && -z $(find "$root/tools/recomp/dxvk-patches" -newer "$dxvkdir/lib/libdxvk_d3d9.so" -print -quit) ]] ||
        "$root/tools/recomp/build-dxvk.sh" linux
    [[ -f $ffdir/lib/libavcodec.so ]] || "$root/tools/recomp/build-ffmpeg.sh" linux
    local opt=(-O2 -g -DNDEBUG -fno-strict-aliasing -ffp-contract=off -ffunction-sections $ARCH_FLAGS)
    local host_objects=()
    if [[ ${FO2_CMAKE:-0} != full ]]; then
        source "$root/tools/recomp/guest-objects.sh"
    fi
    if [[ ${FO2_CMAKE:-0} == 1 || ${FO2_CMAKE:-0} == full ]]; then
        source "$root/tools/recomp/cmake-host.sh" linux runtime "$out"
    else
        build_shell_host
        "$CXX" -o "$out" $ARCH_FLAGS "${readable_link[@]}" "${host_objects[@]}" "${guest_objects[@]}" \
            $(pkg-config --libs sdl3) "-L$dxvkdir/lib" -ldxvk_d3d9 "-Wl,-rpath,$dxvkdir/lib" \
            -lpthread -ldl -lm -rdynamic -no-pie
    fi
    # the runtime's own game files: fo2recomp.bfs, an archive the runtime adds to the game's (pad icons, graphics
    # options, the game's menus and texts edited: tools/recomp/data/make_recomp_archive.py, from FO2_GAME_DIR)
    python3 -I "$root/tools/recomp/data/make_recomp_archive.py" "${FO2_GAME_DIR:-$root/assets/FlatOut2}" "$(dirname "$out")/fo2recomp"
    echo "built $out ($(stat -c %s "$out") bytes)"
}

case $what in
    guest) build_guest ;;
    host|all) build_guest; build_host ;;
    *) echo "usage: $0 [guest|host|all]" >&2; exit 2 ;;
esac
