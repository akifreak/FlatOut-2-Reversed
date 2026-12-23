#!/usr/bin/env bash
# The stable gate: everything that has to hold for a published nightly before it may become a stable release.
# Dev only: it needs the game, a long time and a lot of memory and disk. Never part of a kit.
#
#   tools/release/gate.sh <nightly tag> [game directory]
#
# One fresh directory per invocation, /tmp/opencode/gate/<tag>-<time>/ (GATE_BASE overrides the base). Steps, in
# order; the first failing step ends the run (the report says which):
#   download   each asset of the public release into its own new, empty directory (generic User-Agent, no
#              credentials), then all of them hard-linked into assets/
#   verify     sha256sum -c against the release's SHA256SUMS, then promote_check.sh with the tag's commit
#   check_kit  tools/release/check_kit.py on both archives; then each kit extracted into its own empty directory
#   linux      the Linux kit's fo2build.py with the system Python (-I) under the sampler (peak memory, peak disk of
#              work and out), limit 90 min; then smoke.sh linux, smoke.sh race and smoke.sh installed with the
#              installed fo2.x86_64
#   wine       the Windows kit's python.exe -I fo2build.py under Wine with an isolated WINEPREFIX, limit 6 h; then
#              smoke.sh win64 and smoke.sh installed on the installed FlatOut2.exe; smoke.sh race under Wine is a
#              "gap" step (reported, not blocking: the trace path is a Unix path, see NOTES-G.md)
#   compare    tools/release/gate_compare.py on the two work folders' build/gen and build/include (counts only);
#              anything unexplained fails
#   game       the game folder is unchanged (file list, sizes and times) after the whole run
# report.txt in the run directory (it stays local: it names no game content, but nothing is uploaded anywhere):
# pass/fail per step, times, peak memory and disk, the verified SHA256SUMS digest. Exit code 0 only if every
# blocking step passed. GATE_SKIP_WINE=1 skips the wine step and the comparison (a partial gate: the report says so
# and the exit code is 3). GATE_PYTHON is the Python for the Linux build (needs capstone and pefile). GATE_LINUX_LIMIT / GATE_WINE_LIMIT are the build limits in seconds. GATE_MIN_FREE_GB
# (default 60) is the free disk space required at the start.
set -uo pipefail

tag=${1:?usage: gate.sh <nightly tag> [game directory]}
[[ $tag =~ ^nightly-[0-9]{8}-[0-9a-f]{7,40}$ ]] || { echo "not a nightly tag: $tag" >&2; exit 2; }
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
game=${2:-${FO2_GAME_DIR:-$root/assets/FlatOut2}}
[[ -f $game/FlatOut2.exe && -f $game/data.bfs ]] || { echo "not a game folder: $game" >&2; exit 2; }
game=$(realpath -- "$game")
for tool in curl jq sha256sum tar zstd unzip python3 gamescope; do
    command -v "$tool" >/dev/null || { echo "gate: needs $tool" >&2; exit 2; }
done
skip_wine=${GATE_SKIP_WINE:-0}
if [[ $skip_wine != 1 ]]; then
    for tool in wine winepath; do command -v "$tool" >/dev/null || { echo "gate: needs $tool (or GATE_SKIP_WINE=1)" >&2; exit 2; }; done
fi
slug=${FO2_RELEASE_REPO:-}
if [[ -z $slug ]]; then
    slug=$(git -C "$root" remote get-url origin 2>/dev/null | sed -n 's#.*github\.com[:/]\(.*[^/]\)\(\.git\)\?$#\1#p' | sed 's/\.git$//')
fi
[[ $slug =~ ^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$ ]] || { echo "gate: no GitHub repository (set FO2_RELEASE_REPO=owner/name)" >&2; exit 2; }

base=${GATE_BASE:-/tmp/opencode/gate}
mkdir -p "$base"
G=$base/$tag-$(date +%Y%m%dT%H%M%S)
mkdir -- "$G" || { echo "gate: $G exists" >&2; exit 2; }
G=$(cd "$G" && pwd)
mkdir "$G/logs" "$G/results"
report=$G/report.txt
min_free=${GATE_MIN_FREE_GB:-60}
free_gb=$(df -P --block-size=1G "$G" | awk 'NR==2 {print $4}')
((free_gb >= min_free)) || { echo "gate: only $free_gb GB free under $base (need $min_free)" >&2; exit 2; }
echo "gate: $G"
{
    echo "gate report for $tag"
    echo "started: $(date -u +%FT%TZ), checkout $(git -C "$root" rev-parse --short HEAD 2>/dev/null)"
    echo "free disk at start: $free_gb GB; MemAvailable: $(awk '/MemAvailable/ {printf "%.1f GB", $2/1048576}' /proc/meminfo)"
} > "$report"

snapshot() { (cd "$game" && find . -printf '%p %y %s %T@\n' | LC_ALL=C sort | sha256sum | cut -d' ' -f1); }
game_before=$(snapshot)
UA="release-check"

line() { echo "$*" | tee -a "$report"; }
fmt_result() {   # <result file> -> "time, peak RSS, peak disk" text
    jq -r '"\(.seconds) s, peak memory \((.peak_rss_kb/1048576*10|floor)/10) GB, lowest MemAvailable \((.min_mem_available_kb/1048576*10|floor)/10) GB" +
           (if .peak_disk_bytes > 0 then ", peak disk \((.peak_disk_bytes/1073741824*10|floor)/10) GB" else "" end) +
           (if (.peak_disk_by_dir // [] | length) > 1 then " (" + ([.peak_disk_by_dir[] | "\(.dir|split("/")|last) \((.bytes/1073741824*10|floor)/10) GB"] | join(", ")) + ")" else "" end)' "$1"
}
finish() {
    local code=$1
    line "overall: $([[ $code == 0 ]] && echo PASS || echo "FAIL/INCOMPLETE ($code)")"
    line "report: $report"
    exit "$code"
}
# step <name> <blocking|gap> <limit seconds> <disk dirs, colon separated or -> <env match or -> -- command...
step() {
    local name=$1 kind=$2 limit=$3 disk=$4 match=$5
    shift 6
    local args=(--limit "$limit" --result "$G/results/$name.json")
    local d
    if [[ $disk != - ]]; then
        local IFS=:
        for d in $disk; do args+=(--disk "$d"); done
    fi
    [[ $match != - ]] && args+=(--env-match "$match")
    echo "gate: step $name ..."
    python3 -I "$root/tools/release/gate_run.py" "${args[@]}" -- "$@" > "$G/logs/$name.log" 2>&1
    local code=$? status=PASS
    if ((code != 0)); then
        if [[ $kind == gap ]]; then status=GAP; else status=FAIL; fi
    fi
    line "$status  $name ($kind): exit $code, $(fmt_result "$G/results/$name.json" 2>/dev/null || echo 'no result')"
    if [[ $status == FAIL ]]; then
        tail -n 15 "$G/logs/$name.log" | sed 's/^/    | /'
        line "stopped at $name; log: $G/logs/$name.log"
        finish 1
    fi
}
# plain steps without the sampler
check() {   # <name> <command...>
    local name=$1
    shift
    if "$@" > "$G/logs/$name.log" 2>&1; then line "PASS  $name"; else
        line "FAIL  $name"; tail -n 15 "$G/logs/$name.log" | sed 's/^/    | /'
        line "stopped at $name; log: $G/logs/$name.log"
        finish 1
    fi
}

# ---- download: each asset into a new, empty directory of its own
repo_url=https://github.com/$slug
api=$(curl -fsS --proto '=https' -A "$UA" "https://api.github.com/repos/$slug/releases/tags/$tag") \
    || { line "FAIL  download: no release $tag"; finish 1; }
jq -e '.prerelease == true and .draft == false' <<< "$api" >/dev/null || { line "FAIL  download: $tag is not a published prerelease"; finish 1; }
mapfile -t names < <(jq -r '.assets[].name' <<< "$api")
((${#names[@]} >= 1 && ${#names[@]} <= 12)) || { line "FAIL  download: ${#names[@]} assets"; finish 1; }
mkdir "$G/dl" "$G/assets"
for name in "${names[@]}"; do
    [[ $name =~ ^[A-Za-z0-9._+-]+$ ]] || { line "FAIL  download: odd asset name"; finish 1; }
    mkdir "$G/dl/$name.d"
    curl -fsSL --proto '=https' --proto-redir '=https' -A "$UA" -o "$G/dl/$name.d/$name" "$repo_url/releases/download/$tag/$name" \
        || { line "FAIL  download: $name"; finish 1; }
    ln "$G/dl/$name.d/$name" "$G/assets/$name"
done
line "PASS  download (${#names[@]} assets)"

# the commit the tag points at, independent of the files
ref=$(curl -fsS --proto '=https' -A "$UA" "https://api.github.com/repos/$slug/git/ref/tags/$tag") || { line "FAIL  tag lookup"; finish 1; }
sha=$(jq -r '.object.sha' <<< "$ref")
if [[ $(jq -r '.object.type' <<< "$ref") == tag ]]; then
    sha=$(curl -fsS --proto '=https' -A "$UA" "https://api.github.com/repos/$slug/git/tags/$sha" | jq -r '.object.sha')
fi
[[ $sha =~ ^[0-9a-f]{40}$ ]] || { line "FAIL  tag lookup: no commit"; finish 1; }
echo "commit: $sha" >> "$report"

# ---- verify
check sha256sum_c bash -c 'cd "$1" && sha256sum --strict -c SHA256SUMS' _ "$G/assets"
check promote_check bash "$root/tools/release/promote_check.sh" "$G/assets" "$tag" "$sha"
digest=$(sha256sum "$G/assets/SHA256SUMS" | cut -d' ' -f1)
line "SHA256SUMS digest: $digest"

# ---- the archives: check_kit (reads, never executes), then one empty directory per kit
cd "$G" || exit 2
check check_kit_linux python3 -I "$root/tools/release/check_kit.py" "$G/assets/fo2-kit-linux-x64.tar.zst"
check check_kit_win python3 -I "$root/tools/release/check_kit.py" "$G/assets/fo2-kit-win-x64.zip"
mkdir "$G/linux" "$G/linux/kit" "$G/linux/work" "$G/linux/out" "$G/wine" "$G/wine/kit" "$G/wine/work" "$G/wine/out"
check extract_linux tar --zstd -xf "$G/assets/fo2-kit-linux-x64.tar.zst" -C "$G/linux/kit" --no-same-owner --no-same-permissions
check extract_win unzip -q "$G/assets/fo2-kit-win-x64.zip" -d "$G/wine/kit"
lk=$G/linux/kit
wk=$G/wine/kit
# the builder's Python: GATE_PYTHON, else the system python3, else the .venv of this or the main checkout
common=$(cd "$root" && cd "$(git rev-parse --git-common-dir 2>/dev/null)/.." 2>/dev/null && pwd)
py=
for candidate in "${GATE_PYTHON:-}" python3 "$root/.venv/bin/python" "$common/.venv/bin/python"; do
    [[ -n $candidate ]] && "$candidate" -I -c 'import capstone, pefile' 2>/dev/null && { py=$candidate; break; }
done
[[ -n $py ]] || { line "FAIL  no Python with capstone and pefile (set GATE_PYTHON)"; finish 1; }
echo "builder python: $py" >> "$report"

# ---- Linux
step linux_build blocking "${GATE_LINUX_LIMIT:-5400}" "$G/linux/work:$G/linux/out" - -- \
    "$py" -I "$lk/tools/release/fo2build.py" --game "$game" --work "$G/linux/work" --out "$G/linux/out"
[[ -x $G/linux/out/fo2.x86_64 ]] || { line "FAIL  linux_build left no fo2.x86_64"; finish 1; }
export FO2_GAME_DIR=$game
FO2_EXE=$G/linux/out/fo2.x86_64 step linux_smoke blocking 600 - - -- bash "$root/tools/recomp/smoke.sh" linux "$game"
FO2_EXE=$G/linux/out/fo2.x86_64 step linux_race blocking 900 - - -- bash "$root/tools/recomp/smoke.sh" race "$game"
step linux_installed blocking 600 - - -- bash "$root/tools/recomp/smoke.sh" installed "$G/linux/out" "$game"

# ---- Wine
partial=0
if [[ $skip_wine == 1 ]]; then
    line "SKIP  wine, compare (GATE_SKIP_WINE=1): the gate is partial"
    partial=1
else
    export WINEPREFIX=$G/wineprefix WINEDEBUG=-all WINEARCH=win64
    check wine_prefix env WINEDLLOVERRIDES="mscoree,mshtml=d" wine wineboot -i
    wpy=$wk/tools/python/python.exe
    [[ -f $wpy ]] || { line "FAIL  no python.exe in the Windows kit"; finish 1; }
    w() { winepath -w "$1" 2>/dev/null | tr -d '\r'; }
    step wine_build blocking "${GATE_WINE_LIMIT:-21600}" "$G/wine/work:$G/wine/out" "WINEPREFIX=$WINEPREFIX" -- \
        env WINEDLLOVERRIDES="mscoree,mshtml=d" wine "$wpy" -I "$(w "$wk/tools/release/fo2build.py")" \
            --game "$(w "$game")" --work "$(w "$G/wine/work")" --out "$(w "$G/wine/out")"
    [[ -f $G/wine/out/FlatOut2.exe ]] || { line "FAIL  wine_build left no FlatOut2.exe"; finish 1; }
    FO2_EXE=$G/wine/out/FlatOut2.exe step wine_smoke blocking 900 - - -- bash "$root/tools/recomp/smoke.sh" win64 "$game"
    FO2_WINE=1 FO2_EXE=$G/wine/out/FlatOut2.exe step wine_race gap 1800 - - -- bash "$root/tools/recomp/smoke.sh" race "$game"
    step wine_installed blocking 900 - - -- bash "$root/tools/recomp/smoke.sh" installed "$G/wine/out" "$game"
    wineserver -k >/dev/null 2>&1 || true

    # ---- the two work folders' generated files
    check compare python3 -I "$root/tools/release/gate_compare.py" "$G/linux/work" "$G/wine/work" --names "$G/compare-names.txt"
    line "$(grep '^compare:' "$G/logs/compare.log")"
fi

# ---- the game folder
if [[ $(snapshot) == "$game_before" ]]; then line "PASS  game folder unchanged"; else line "FAIL  game folder changed"; finish 1; fi
((partial)) && finish 3
finish 0
