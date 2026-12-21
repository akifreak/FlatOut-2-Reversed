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
