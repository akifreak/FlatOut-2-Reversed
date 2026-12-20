#!/usr/bin/env bash
# A fake executable checks the launcher's working directory and arguments.
set -euo pipefail
project=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
game="$tmp/game files"
run="$tmp/working directory"
mkdir -p "$game"/{mods/empty,Savegame} "$tmp/tools/recomp" "$tmp/build"
cp "$project/tools/recomp/run.sh" "$tmp/tools/recomp/"
echo original > "$game/Savegame/options.cfg"
echo data > "$game/data.bfs"
echo extra > "$game/mods/custom file"
cat > "$tmp/build/fo2.x86_64" <<'STUB'
#!/usr/bin/env bash
set -eu
[[ $PWD == "$FO2_RUN_DIR" && $1 == 'two words' ]]
[[ -d gamedata/mods/empty && -f 'gamedata/mods/custom file' ]]
echo local > gamedata/Savegame/options.cfg
STUB
chmod +x "$tmp/build/fo2.x86_64"

export FO2_WINE=0 FO2_RUN_DIR=$run
launcher=$tmp/tools/recomp/run.sh
"$launcher" "$game" -- 'two words'
[[ $game/data.bfs -ef $run/gamedata/data.bfs ]]
[[ $(cat "$game/Savegame/options.cfg") == original ]]
[[ $(cat "$run/gamedata/Savegame/options.cfg") == local ]]

# A source nested under the target (or vice versa) would copy its own output.
if FO2_RUN_DIR="$game/subdirectory" "$launcher" "$game" -- 'two words' > "$tmp/overlap.log" 2>&1; then
    exit 1
fi
grep -F 'overlap' "$tmp/overlap.log"
[[ ! -e $game/subdirectory ]]

# The documented game directory override must also work from another cwd.
export FO2_GAME_DIR=$game FO2_RUN_DIR="$tmp/second"
(cd "$tmp" && "$launcher" -- 'two words')
[[ -f $FO2_RUN_DIR/gamedata/data.bfs ]]

ln -s "$game" "$game/mods/loop"
if "$launcher" "$game" -- 'two words' > "$tmp/loop.log" 2>&1; then exit 1; fi
grep -F 'Recursive game directory link' "$tmp/loop.log"
