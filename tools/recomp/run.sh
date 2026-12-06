#!/usr/bin/env bash
# Run build/fo2.x86_64 on the desktop — the game-side part of upstream's port/FlatOut 2.sh, without the
# handheld parts (clocks, VT, Wi-Fi, update check).
#
#   tools/recomp/run.sh [game dir] [-- extra args]     (default game dir: "assets/FlatOut2")
#
# The game runs in build/run/: gamedata/ links to every file of the game dir, Savegame/ is real and local,
# so the install under assets/ is never written. Log: build/run/log.txt.
# Env: FO2_RENDER (default 1280x720), and any FO2_* / NFSU2_* variable of upstream's README.
#      FO2_WINE=1: run the Windows build (build/win64/FlatOut2/FlatOut2.exe) under Wine instead, in the same
#      build/run/ directory (WINEPREFIX default build/wineprefix).
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
game="$root/assets/FlatOut2"
if [[ ${1:-} && $1 != -- ]]; then game=$1; shift; fi
[[ ${1:-} == -- ]] && shift || true
bin=$root/build/fo2.x86_64
run=$root/build/run
launch=()
if [[ ${FO2_WINE:-} == 1 ]]; then
    bin=$root/build/win64/FlatOut2/FlatOut2.exe
    [[ -f $bin ]] || { echo "no $bin: run tools/recomp/build-win64.sh" >&2; exit 1; }
    export WINEPREFIX=${WINEPREFIX:-$root/build/wineprefix} WINEDEBUG=${WINEDEBUG:--all}
    # SDL3.dll is found next to the exe; Wine passes the FO2_* / NFSU2_* environment through
    # DXVK's d3d9.dll and dxgi.dll sit beside the exe; Wine would take its own dxgi.dll first
    export WINEDLLOVERRIDES="${WINEDLLOVERRIDES:-dxgi,d3d9=n,b}"
    launch=(wine)
fi
[[ -f $bin ]] || { echo "no $bin: run tools/recomp/build.sh" >&2; exit 1; }

# Hard links, not symlinks: the runtime refuses a symlink that leaves its data root ("Guest symlink leaves
# data root"). Same filesystem as assets/, so no space is used; otherwise a reflink or plain copy.
mkdir -p "$run/gamedata/Savegame"
link_tree() {   # <src dir> <dst dir>
    local f name
    for f in "$1"/*; do
        name=$(basename "$f")
        [[ $name == Savegame ]] && continue
        [[ -L $2/$name ]] && rm -f "$2/$name"   # symlinks from an earlier version of this script
        if [[ -d $f ]]; then mkdir -p "$2/$name"; link_tree "$f" "$2/$name"
        elif [[ ! -e $2/$name ]]; then ln "$f" "$2/$name" 2>/dev/null || cp --reflink=auto "$f" "$2/$name"
        fi
    done
}
link_tree "$game" "$run/gamedata"

# FO2_RENDER: the environment, else flatout2.cfg (the first of build/run/ and gamedata/, as the runtime reads
# it), else 1280x720. Read here because device.cfg below needs the same size.
if [[ -z ${FO2_RENDER:-} ]]; then
    for cfg in "$run/flatout2.cfg" "$run/gamedata/flatout2.cfg"; do
        [[ -f $cfg ]] || continue
        FO2_RENDER=$(sed -n 's/#.*//; s/^[[:space:]]*FO2_RENDER[[:space:]]*=[[:space:]]*\([0-9]*x[0-9]*\).*/\1/p' "$cfg" | tail -1)
        break
    done
fi
export FO2_RENDER=${FO2_RENDER:-1280x720}
# The game checks the display mode stored in device.cfg against the adapter's modes, which list only
# FO2_RENDER; a mismatch reruns its auto-configuration at every boot (upstream NOTES.md, "Graphics back to
# Very High"). Store the render size, as upstream's launcher does.
device=$run/gamedata/Savegame/device.cfg
if [[ -f $device && $(stat -c %s "$device") -ge 132 ]]; then
    putdw() { printf '%08x' "$2" | sed 's/\(..\)\(..\)\(..\)\(..\)/\\x\4\\x\3\\x\2\\x\1/' | xargs -0 printf |
              dd of="$device" bs=1 seek="$1" conv=notrunc status=none; }
    putdw 120 "${FO2_RENDER%x*}"; putdw 124 "${FO2_RENDER#*x}"; putdw 128 32
fi

cd "$run"
[[ -f log.txt ]] && mv -f log.txt log.prev.txt
echo "FlatOut 2 (recompiled, x86-64${launch:+, Windows build under Wine}), $(date), render $FO2_RENDER" | tee log.txt
exec "${launch[@]}" "$bin" "$@" > >(tee -a log.txt) 2>&1
