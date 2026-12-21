#!/usr/bin/env bash
# Run build/fo2.x86_64 on the desktop — the game-side part of upstream's port/FlatOut 2.sh, without the
# handheld parts (clocks, VT, Wi-Fi, update check).
#
#   tools/recomp/run.sh [game dir] [-- extra args]     (default game dir: "assets/FlatOut2")
#
# The game runs in build/run/: gamedata/ links to every file of the game dir, Savegame/ is real and local,
# so the install under assets/ is never written. Log: build/run/log.txt.
# FO2_GAME_DIR overrides the default game directory. A positional path takes precedence.
# FO2_RUN_DIR selects a separate working directory and Savegame for automated runs.
# Env: FO2_RENDER (forces the render size; default: the game's setting), and any FO2_* / NFSU2_* variable of
#      upstream's README.
#      FO2_TEXTURE_PACK (default: build/upscale/pack when it has an index.txt; 0 = without).
#      FO2_EXE: run this executable instead of build/fo2.x86_64 (or the Windows exe with FO2_WINE=1): a reference
#      build, or the build of an unpacked release kit.
#      FO2_WINE=1: run the Windows build (build/win64/FlatOut2/FlatOut2.exe) under Wine instead, in the same
#      build/run/ directory (WINEPREFIX default build/wineprefix).
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
game=${FO2_GAME_DIR:-$root/assets/FlatOut2}
if [[ ${1:-} && $1 != -- ]]; then game=$1; shift; fi
[[ ${1:-} == -- ]] && shift || true
bin=${FO2_EXE:-$root/build/fo2.x86_64}
run=${FO2_RUN_DIR:-$root/build/run}
launch=()
if [[ ${FO2_WINE:-} == 1 ]]; then
    bin=${FO2_EXE:-$root/build/win64/FlatOut2/FlatOut2.exe}
    [[ -f $bin ]] || { echo "no $bin: run tools/recomp/build-win64.sh" >&2; exit 1; }
    export WINEPREFIX=${WINEPREFIX:-$root/build/wineprefix} WINEDEBUG=${WINEDEBUG:--all}
    # SDL3.dll is found next to the exe; Wine passes the FO2_* / NFSU2_* environment through
    # DXVK's d3d9.dll and dxgi.dll sit beside the exe; Wine would take its own dxgi.dll first
    export WINEDLLOVERRIDES="${WINEDLLOVERRIDES:-dxgi,d3d9=n,b}"
    launch=(wine)
fi
[[ -f $bin ]] || { echo "no $bin: run tools/recomp/build.sh" >&2; exit 1; }
bin=$(realpath -- "$bin")   # FO2_EXE may be relative; the game runs in another directory

[[ -d $game ]] || { echo "Missing game directory: $game" >&2; exit 1; }
game=$(realpath -- "$game")
run=$(realpath -m -- "$run")
data=$(realpath -m -- "$run/gamedata")
if [[ $run/ == "${game%/}/"* || $game/ == "${data%/}/"* || $data/ == "${game%/}/"* ]]; then
    echo "Game directory and launch output overlap: $game, $run/gamedata" >&2
    exit 1
fi

# Hard links, not symlinks: the runtime refuses a symlink that leaves its data root ("Guest symlink leaves
# data root"). Same filesystem as assets/, so no space is used; otherwise a reflink or plain copy.
shopt -s nullglob
mkdir -p "$run/gamedata/Savegame"
link_tree() {   # <src dir> <dst dir>
    local f name target parent
    local ancestors=("${ancestors[@]}" "$1")
    for f in "$1"/*; do
        name=${f##*/}
        [[ ${name,,} == savegame ]] && continue
        if [[ -L $f && -d $f ]]; then
            target=$(realpath -- "$f")
            if [[ $target/ == "${data%/}/"* || $data/ == "${target%/}/"* ]]; then
                echo "Game directory link and launch output overlap: $f" >&2
                return 1
            fi
            for parent in "${ancestors[@]}"; do
                if [[ $target -ef $parent ]]; then
                    echo "Recursive game directory link: $f" >&2
                    return 1
                fi
            done
        fi
        [[ -L $2/$name ]] && rm -f "$2/$name"   # symlinks from an earlier version of this script
        if [[ -d $f ]]; then mkdir -p "$2/$name"; link_tree "$f" "$2/$name"
        elif [[ ! -e $2/$name ]]; then ln "$f" "$2/$name" 2>/dev/null || cp --reflink=auto "$f" "$2/$name"
        fi
    done
}
link_tree "$game" "$run/gamedata"

# The display mode is the game's own (Savegame/device.cfg, its graphics options); a first start takes the primary
# display's native size. FO2_RENDER=WxH (environment or flatout2.cfg) forces a size at every start.

# The HD texture pack of tools/recomp/upscale (pack_textures.py) when there is one; FO2_TEXTURE_PACK=0 turns it off
[[ -z ${FO2_TEXTURE_PACK+set} && -f $root/build/upscale/pack/index.txt ]] && export FO2_TEXTURE_PACK=$root/build/upscale/pack

cd "$run"
[[ -f log.txt ]] && mv -f log.txt log.prev.txt
echo "FlatOut 2 (recompiled, x86-64${launch:+, Windows build under Wine}), $(date), render ${FO2_RENDER:-as set in the game}" | tee log.txt
exec "${launch[@]}" "$bin" "$@" > >(tee -a log.txt) 2>&1
