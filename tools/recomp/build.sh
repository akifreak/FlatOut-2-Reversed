#!/usr/bin/env bash
# Compile the lifted code and the runtime natively for x86-64 Linux — a port of the upstream
# build_guest.ps1 / build_host.ps1 (aarch64 via zig) to the host clang. Run tools/recomp/lift.sh first.
#
#   tools/recomp/build.sh [guest|host|all]      (default: all)
#
# Env: RENDERER=gles|dxvk (default gles): the D3D9 backend behind the game's device. gles is upstream's
#      D3D9 -> GLES translation (build/fo2.x86_64); dxvk is DXVK's Vulkan D3D9 (build/fo2-dxvk.x86_64,
#      needs tools/recomp/build-dxvk.sh first). JOBS (default nproc), CC/CXX (default clang/clang++), ARCH_FLAGS (default -march=x86-64-v2),
#      OPT (default -O2), EXTRA_FLAGS (appended to the guest flags).
# Needs the dev packages of SDL2, EGL and GLESv2 (Mesa); found through pkg-config.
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
renderer=${RENDERER:-gles}
dxvkdir=$root/build/dxvk/linux-install
case $renderer in
    gles) hobj=$root/build/host-obj; out=$root/build/fo2.x86_64 ;;
    dxvk) hobj=$root/build/host-obj-dxvk; out=$root/build/fo2-dxvk.x86_64
          [[ -f $dxvkdir/lib/libdxvk_d3d9.so ]] || { echo "no DXVK: run tools/recomp/build-dxvk.sh" >&2; exit 1; } ;;
    *) echo "RENDERER must be gles or dxvk" >&2; exit 2 ;;
esac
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

build_guest() {
    mkdir -p "$gobj"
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
    export GUEST_FLAGS="${guest_flags[*]@Q}" OPT
    # biggest first, so the long ones start early; skip objects newer than their source
    find "$gen" -maxdepth 1 -name '*recomp_*.c' -printf '%s %p\n' | sort -rn | cut -d' ' -f2- |
    while read -r src; do
        o=$gobj/$(basename "${src%.c}").o
        [[ -f $o && $o -nt $src ]] || printf '%s\0' "$src"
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

build_host() {
    mkdir -p "$hobj"
    local opt=(-O2 -g -DNDEBUG -fno-strict-aliasing -ffp-contract=off -ffunction-sections $ARCH_FLAGS)
    local mojodef=(-DSUPPORT_PROFILE_ARB1=0 -DSUPPORT_PROFILE_ARB1_NV=0 -DSUPPORT_PROFILE_HLSL=0
        -DSUPPORT_PROFILE_METAL=0 -DSUPPORT_PROFILE_D3D=0 -DSUPPORT_PROFILE_BYTECODE=0
        -DSUPPORT_PROFILE_SPIRV=0 -DSUPPORT_PROFILE_GLSPIRV=0
        -DMOJOSHADER_DEPTH_CLIPPING -DMOJOSHADER_FLIP_RENDERTARGET)
    local dxvk=$sdk/dxvk/native
    local sdlinc=("-I$sdk" "-I$sdk/SDL2")
    local glesinc=("-I$rt/d3d9_gles" "-I$mojo" "-I$sdk/dxvk" "-I$dxvk" "-I$dxvk/windows" "-I$dxvk/directx" "${sdlinc[@]}")
    # build/include first: this lift's exe profile shadows the upstream copy in runtime/native
    local appinc=("-I$inc" "-I$rinc" "-I$sdk/dxvk" "-I$rt/host" "-I$rt/d3d9_gles" "-I$rt/guest"
        "-I$rt/native" "-I$sdk/recomp32" "-I$sdk/win32hle" "${sdlinc[@]}"
        -isystem "$dxvk" -isystem "$dxvk/windows" -isystem "$dxvk/directx")
    # NFS_R36S + NFS_GLES: upstream's handheld path (D3D9 -> GLES through MojoShader), which Mesa serves too
    local appdef=(-DRECOMP_TLS=__thread -DRECOMP_TLS_STRUCT -DNFS_PARALLEL_GUEST -DNFS_FIXED_GUEST_BASE=0x1000000000ULL
        -DNFS_R36S -DNFS_GLES -DNFS_D3D9_BACKEND -DNFS_SDL_AUDIO -DRECOMP_STRICT_ICALL -DRECOMP_X87_WINDOW
        -DFO2_D3DX_LIFTED "${mojodef[@]}")

    local pids=() names=()
    unit() {   # <compiler> <source> <flags...>
        local cc=$1 src=$2; shift 2
        local name; name=$(basename "${src%.*}")
        ( "$cc" -c "$src" -o "$hobj/$name.o" "$@" 2> "$hobj/$name.log" ) &
        pids+=($!); names+=("$name")
    }
    if [[ $renderer == gles ]]; then
        unit "$CXX" "$rt/d3d9_gles/d3d9_gles.cpp" -std=c++17 "${opt[@]}" "${mojodef[@]}" -DNFS_R36S -DNFS_GLES "${glesinc[@]}"
        for s in mojoshader.c mojoshader_common.c profiles/mojoshader_profile_common.c profiles/mojoshader_profile_glsl.c; do
            unit "$CC" "$mojo/$s" "${opt[@]}" "${mojodef[@]}" -DNFS_R36S -DNFS_GLES "-I$mojo"
        done
    else
        # DXVK's own headers (the library's version) replace upstream's copy of the native ones; no NFS_GLES,
        # NFS_DXVK selects the window creation and the glue in dxvk_host.cpp
        appdef=("${appdef[@]/-DNFS_GLES/-DNFS_DXVK}")
        local dx=$dxvkdir/include/dxvk
        appinc=("${appinc[@]:0:${#appinc[@]}-6}" -isystem "$dx" -isystem "$dx/windows" -isystem "$dx/directx")
        unit "$CXX" "$root/tools/recomp/dxvk/dxvk_host.cpp" -std=c++17 "${opt[@]}" "${appdef[@]}" "-I$rt/d3d9_gles" "${sdlinc[@]}" -isystem "$dx" -isystem "$dx/windows" -isystem "$dx/directx"
    fi
    for s in host/main.cpp guest/guest_runtime.cpp guest/d3d9_bridge.cpp; do
        unit "$CXX" "$rt/$s" -std=c++17 "${opt[@]}" "${appdef[@]}" "${appinc[@]}"
    done
    for s in native/as2_native.c native/fo2_video.c; do
        unit "$CC" "$rt/$s" "${opt[@]}" "${appdef[@]}" "${appinc[@]}"
    done
    local failed=0 i
    for i in "${!pids[@]}"; do
        if wait "${pids[$i]}"; then echo "  CC ${names[$i]}"
        else failed=$((failed + 1)); echo "  FAILED ${names[$i]}:"; grep -m15 'error:' "$hobj/${names[$i]}.log" | sed 's/^/    /'
        fi
    done
    (( failed == 0 )) || { echo "host: $failed failed"; exit 1; }

    # the system's SDL2 and Mesa's GLES/EGL replace upstream's device library and soname stubs
    if [[ $renderer == gles ]]; then
        gfx=($(pkg-config --libs sdl2 glesv2 egl))
    else
        gfx=($(pkg-config --libs sdl2) "-L$dxvkdir/lib" -ldxvk_d3d9 "-Wl,-rpath,$dxvkdir/lib")
    fi
    "$CXX" -o "$out" $ARCH_FLAGS "$hobj"/*.o "$gobj"/*.o \
        "${gfx[@]}" -lpthread -ldl -lm -rdynamic -no-pie
    echo "built $out ($(stat -c %s "$out") bytes)"
}

case $what in
    guest) build_guest ;;
    host) build_host ;;
    all) build_guest; build_host ;;
    *) echo "usage: $0 [guest|host|all]" >&2; exit 2 ;;
esac
