#!/usr/bin/env bash
# Start a built executable on Linux, render frames, and exercise the normal
# shutdown path. Each run gets a new Savegame, independent of build/run.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
if [[ ${1:-} == race ]]; then
    # An automated race (race.sh) with the physics trace, then plausibility checks on the trace: enough steps, eight
    # bodies at least, no NaN or infinity, the cars leave the grid. The game is not deterministic (its clock, the
    # menus' random numbers and the grid's draw differ from run to run), so two traces cannot be compared bit for
    # bit; the bit for bit comparison is tests/math/check.py --lift. FO2_EXE tests another executable.
    game=${2:-${FO2_GAME_DIR:-$root/assets/FlatOut2}}
    mkdir -p "$root/build"
    work=$(mktemp -d "$root/build/smoke-race.XXXXXX")
    echo "Race test: $work"
    "$root/tools/recomp/race.sh" "$work" "$game"
    python3 -I "$root/tools/recomp/race_check.py" check "$work/trace.bin"
    [[ ! -f $work/counts.txt ]] || python3 -I "$root/tools/recomp/race_check.py" counts "$work/counts.txt"
    rm -rf "$work/gamedata"
    echo "race: reached, 8 cars on the grid, finite and moving, clean exit"
    exit 0
fi
if [[ ${1:-} == installed ]]; then
    # The installed game as the launcher starts it: the install folder (fo2.x86_64 or FlatOut2.exe, built by
    # fo2build.py) is the working directory, no arguments, the game finds its data in <install>/gamedata. No run.sh,
    # no FO2_EXE, no FO2_RUN_DIR. Only what a test needs is added (the headless display, the key script and the
    # scripted quit). The game folder (third argument, default FO2_GAME_DIR or assets/FlatOut2) must come out of
    # the run unchanged: its file list, sizes and times are compared before and after. The same markers as the
    # linux and win64 modes. Under Wine set WINEPREFIX; the Windows exe is run with wine.
    #   smoke.sh installed <install dir> [game directory]
    inst=${2:?usage: $0 installed <install dir> [game directory]}
    game=${3:-${FO2_GAME_DIR:-$root/assets/FlatOut2}}
    inst=$(cd "$inst" && pwd)
    launch=()
    if [[ -f $inst/fo2.x86_64 ]]; then exe=./fo2.x86_64; label=installed-linux
    elif [[ -f $inst/FlatOut2.exe ]]; then
        exe=./FlatOut2.exe; label=installed-win64; launch=(wine)
        export WINEDEBUG=${WINEDEBUG:--all} WINEDLLOVERRIDES="${WINEDLLOVERRIDES:-dxgi,d3d9=n,b}"
        command -v wine >/dev/null || { echo "Install Wine to run this test" >&2; exit 1; }
    else echo "No fo2.x86_64 or FlatOut2.exe in $inst" >&2; exit 1; fi
    [[ -d $inst/gamedata ]] || { echo "No $inst/gamedata: the install does not carry its game data" >&2; exit 1; }
    [[ -f $game/data.bfs ]] || { echo "Missing $game/data.bfs" >&2; exit 1; }
    command -v gamescope >/dev/null || { echo "Install Gamescope to run this test" >&2; exit 1; }
    snapshot() { (cd "$game" && find . -printf '%p %y %s %T@\n' | LC_ALL=C sort | sha256sum | cut -d' ' -f1); }
    before=$(snapshot)
    work=$(mktemp -d "${TMPDIR:-/tmp}/smoke-installed.XXXXXX")
    echo "Smoke test log: $work/console.log"
    export SDL_AUDIO_DRIVER=dummy SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000
    export FO2_VIDEO=0 FO2_TEXTURE_PACK=0 FO2_RENDER=1280x720 FO2_FULLSCREEN=1 FO2_FF_TRACE=2
    export FO2_PERF=2 FO2_PERF_LOG=perf.csv DXVK_LOG_LEVEL=info
    export NFSU2_KEY_SCRIPT='0;120:f11:20,165:f3:10,195:f3:10,225:f3:10,270:f11:20' NFSU2_TEST_QUIT=420
    unset FO2_RUN_DIR FO2_EXE FO2_GAME_DIR
    rm -f "$inst/perf.csv"
    if ! (cd "$inst" && timeout --kill-after=5s 180s gamescope --backend headless -W 1280 -H 800 -- \
        "${launch[@]}" "$exe" >"$work/console.log" 2>&1); then
        tail -20 "$work/console.log" >&2
        exit 1
    fi
    log=$work/console.log   # the runtime prints its log; run.sh would tee it into log.txt
    for marker in 'performance overlay off' 'performance overlay frame rate' 'performance overlay full' \
                  'Exit: files flushed (0 still open for writing)' 'Clean exit.'; do
        grep -Fq "$marker" "$log" || { echo "Missing runtime event: $marker" >&2; tail -20 "$work/console.log" >&2; exit 1; }
    done
    grep -Fq 'Game Directory: gamedata' "$log" || { echo "The game did not take its local gamedata" >&2; exit 1; }
    after=$(snapshot)
    [[ $before == "$after" ]] || { echo "The game folder changed during the run: $game" >&2; exit 1; }
    echo "$label: started from the install folder with no arguments, menu reached, F3 cycle, scripted quit, clean exit, game folder unchanged"
    exit 0
fi
platform=${1:-linux}
case $platform in
    linux) export FO2_WINE=0 ;;
    win64) export FO2_WINE=1 ;;
    *) echo "usage: $0 [linux|win64|race] [game directory]" >&2; exit 2 ;;
esac
game=${2:-${FO2_GAME_DIR:-$root/assets/FlatOut2}}
[[ -f $game/data.bfs ]] || { echo "Missing $game/data.bfs" >&2; exit 1; }
command -v gamescope >/dev/null || { echo "Install Gamescope to run this test" >&2; exit 1; }

mkdir -p "$root/build"
work=$(mktemp -d "$root/build/smoke-$platform.XXXXXX")
echo "Smoke test log: $work/console.log"
export FO2_RUN_DIR=$work SDL_AUDIO_DRIVER=dummy SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000
# Fit a 16:9 picture to a 16:10 display and toggle fullscreen twice.
export FO2_VIDEO=0 FO2_TEXTURE_PACK=0 FO2_RENDER=1280x720 FO2_FULLSCREEN=1 FO2_FF_TRACE=2
# Keep the full overlay visible across both size changes and cycle all three modes.
export FO2_PERF=2 FO2_PERF_LOG=perf.csv DXVK_LOG_LEVEL=info
export NFSU2_KEY_SCRIPT='0;120:f11:20,165:f3:10,195:f3:10,225:f3:10,270:f11:20' NFSU2_TEST_QUIT=420
if ! timeout --kill-after=5s 90s gamescope --backend headless -W 1280 -H 800 -- \
    "$root/tools/recomp/run.sh" "$game" >"$work/console.log" 2>&1; then
    tail -20 "$work/console.log" >&2
    exit 1
fi

# Gamescope can exit successfully even if the child failed. Check the
# runtime's own log for the scripted quit and the completed file flush.
for marker in 'performance overlay off' 'performance overlay frame rate' 'performance overlay full' \
              'Hotkey Select+Start triggered' 'Exit: files flushed (0 still open for writing)' 'Clean exit.'; do
    if ! grep -Fq "$marker" "$work/log.txt"; then
        echo "Missing runtime event: $marker" >&2
        tail -20 "$work/console.log" >&2
        exit 1
    fi
done
# The runtime logs the requested window size. DXVK reports the actual
# presentation sizes, including the return to fullscreen after the second F11.
if ! awk '
    /Buffer size:/ {
        sub(/\r$/, "")
        if (step == 0 && $NF == "1280x800") step = 1
        else if (step == 1 && $NF == "1088x612") step = 2
        else if (step == 2 && $NF == "1280x800") step = 3
    }
    END { exit step != 3 }
' "$work/log.txt"; then
    echo "Expected fullscreen, windowed, fullscreen at 1280x800, 1088x612, 1280x800" >&2
    grep -E 'Buffer size:|key script|window [0-9]+x' "$work/log.txt" >&2 || true
    exit 1
fi

if ! awk -F, 'NR > 1 && NF == 11 && $2 > 0 && $3 > 0 { ok = 1 } END { exit !ok }' "$work/perf.csv"; then
    echo "Expected frame rate and frame time samples in perf.csv" >&2
    exit 1
fi

# Drop this run's links and any cross-filesystem copies. Keep the logs.
rm -rf "$work/gamedata"
echo "$platform: fullscreen round trip, F3 cycle, performance CSV, scripted quit after 420 frames, no pending writers, clean exit"
