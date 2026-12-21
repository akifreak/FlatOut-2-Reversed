#!/usr/bin/env bash
# One automated race in headless Gamescope, driven by NFSU2_KEY_SCRIPT (title -> profile -> Single Player ->
# Single Race -> the race), with the physics trace on.
#
#   tools/recomp/race.sh <output dir> [game dir]
#
# Writes <output dir>/trace.bin (FO2_PHYSICS_TRACE, format in patch 0036), log.txt and console.log; the run's
# working directory and Savegame are <output dir> itself, so every run starts from an empty profile.
# Env: FO2_EXE (executable to run), FO2_RACE_FRAMES (frames before the scripted quit, default 7000),
#      FO2_WINE=1 (the Windows build under Wine). With an executable from build-counts.sh the run also writes counts.txt. The race is Single Race on the first track,
#      7 AI cars, the player idle.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${1:?usage: race.sh <output dir> [game dir]}
game=${2:-${FO2_GAME_DIR:-$root/assets/FlatOut2}}
[[ -f $game/data.bfs ]] || { echo "Missing $game/data.bfs" >&2; exit 1; }
command -v gamescope >/dev/null || { echo "Install Gamescope to run this test" >&2; exit 1; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
rm -f "$out"/trace.bin "$out"/log.txt "$out"/console.log
frames=${FO2_RACE_FRAMES:-7000}

# Menu steps by frame (the same on every run: the frame counter is the present count): profile name and gender
# at 700-1400, the main menu at 1900, the Single Player page, one step to the right (Single Race), then Enter
# every 200 frames through race type, track, car and start.
script="0;700:enter:10,900:enter:10,1400:enter:10,1700:enter:10,1900:enter:10,2000:right:10,2100:enter:10"
for ((f = 2300; f <= 5500; f += 200)); do script+=",$f:enter:10"; done

export FO2_RUN_DIR=$out SDL_AUDIO_DRIVER=dummy SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0000
export FO2_VIDEO=0 FO2_TEXTURE_PACK=0 FO2_RENDER=1280x720 FO2_AI=7
# A build with the counting layer (tools/recomp/build-counts.sh) writes how often the game called each readable function.
exe=${FO2_EXE:-$root/build/fo2.x86_64}
rm -f "$out"/counts.txt
if [[ ${FO2_WINE:-} != 1 && -f $exe ]] && grep -aq 'FO2_CALL_COUNTS' "$exe"; then export FO2_CALL_COUNTS=$out/counts.txt; fi
export FO2_PHYSICS_TRACE=$out/trace.bin NFSU2_KEY_SCRIPT=$script NFSU2_TEST_QUIT=$frames
timeout --kill-after=5s 600s gamescope --backend headless -W 1280 -H 720 -- \
    "$root/tools/recomp/run.sh" "$game" >"$out/console.log" 2>&1 || {
    tail -20 "$out/console.log" >&2
    exit 1
}
for marker in 'Exit: files flushed (0 still open for writing)' 'Clean exit.'; do
    grep -Fq "$marker" "$out/log.txt" || { echo "Missing runtime event: $marker" >&2; exit 1; }
done
[[ -s $out/trace.bin ]] || { echo "No physics trace: the race was not reached" >&2; exit 1; }
if [[ -n ${FO2_CALL_COUNTS:-} && ! -s $out/counts.txt ]]; then echo "No call counts written" >&2; exit 1; fi
echo "race run ok: $out"
