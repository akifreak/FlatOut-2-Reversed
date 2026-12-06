#!/usr/bin/env bash
# Syntax-check the host units for Windows x64 (development helper): tools/recomp/win64/check.sh [unit...]
root=$(cd "$(dirname "$0")/../../.." && pwd); cd "$root"
export PATH=/opt/llvm-mingw/bin:$PATH
W=tools/recomp/win64; R=build/src/runtime; S=$R/sdk/include; M=build/src/third_party/mojoshader
MD="-DSUPPORT_PROFILE_ARB1=0 -DSUPPORT_PROFILE_ARB1_NV=0 -DSUPPORT_PROFILE_HLSL=0 -DSUPPORT_PROFILE_METAL=0 -DSUPPORT_PROFILE_D3D=0 -DSUPPORT_PROFILE_BYTECODE=0 -DSUPPORT_PROFILE_SPIRV=0 -DSUPPORT_PROFILE_GLSPIRV=0 -DMOJOSHADER_DEPTH_CLIPPING -DMOJOSHADER_FLIP_RENDERTARGET"
AD="-DRECOMP_TLS=__thread -DRECOMP_TLS_STRUCT -DNFS_PARALLEL_GUEST -DNFS_FIXED_GUEST_BASE=0x1000000000ULL -DNFS_R36S -DNFS_GLES -DNFS_D3D9_BACKEND -DNFS_SDL_AUDIO -DRECOMP_STRICT_ICALL -DRECOMP_X87_WINDOW -DFO2_D3DX_LIFTED $MD"
BASE="-include $W/win64_compat.h -I$W/compat"
AI="$BASE -Ibuild/include -Itools/recomp/include -I$S/dxvk -I$R/host -I$R/d3d9_gles -I$R/guest -I$R/native -I$S/recomp32 -I$S/win32hle -I$S -I$S/SDL2"
units=${*:-"host/main.cpp guest/guest_runtime.cpp guest/d3d9_bridge.cpp d3d9_gles/d3d9_gles.cpp native/as2_native.c native/fo2_video.c"}
for u in $units; do
    case $u in
        d3d9_gles/*) cmd="x86_64-w64-mingw32-clang++ -std=c++17 $BASE $MD -DNFS_R36S -DNFS_GLES -I$R/d3d9_gles -I$M -I$S/dxvk -I$S -I$S/SDL2" ;;
        *.cpp) cmd="x86_64-w64-mingw32-clang++ -std=c++17 $AD $AI" ;;
        *) cmd="x86_64-w64-mingw32-clang $AD $AI" ;;
    esac
    out=$($cmd -fsyntax-only -ferror-limit=0 "$R/$u" 2>&1 | grep -E 'error:' | sed 's#^[^ ]*/runtime/##; s#^\./##')
    echo "== $u: $(printf '%s' "$out" | grep -c 'error:') errors"
    printf '%s\n' "$out" | sort | uniq -c | sort -rn | head -${N:-12}
done
