#!/usr/bin/env bash
# The stable gate: everything that has to hold for a published nightly before it may become a stable release.
# Dev only: it needs the game, a long time and a lot of memory and disk. Never part of a kit.
#
#   tools/release/gate.sh <nightly tag> [game directory]
#
# One fresh directory per invocation, /tmp/opencode/gate/<tag>-<time>/ (GATE_BASE overrides the base). Steps, in
# order; the first failing step ends the run (the report says which):
#   download   release layout 2 (docs/release.md): the player release <tag> (a published prerelease with exactly the two
#              launchers) into assets/; the commit by dereferencing the tag; then kit-<commit> (a published prerelease,
#              exactly 10 assets, its tag dereferencing to the same commit) into kit/. Each asset goes into its own new,
#              empty directory first (generic User-Agent, no credentials), then is hard-linked into assets/ or kit/
#   verify     the kit's SHA256SUMS passes tools/release/sums_check.sh (plain names), then `sha256sum --strict -c` over a
#              hard-linked union directory of both sets, then promote_check.sh assets kit <tag> <commit>
#              (promote_check.sh also checks the two launcher files: the AppImage and the exe)
#   check_kit  tools/release/check_kit.py on both archives (in kit/); then the Windows kit extracted into its own empty directory
#   linux      the player's path: the verified AppImage (a checked copy, chmod +x) runs
#              `--headless-install --channel nightly --release <tag> --game <abs> --data-dir <fresh abs>` under
#              `env -i` with an explicit PATH (GATE_LAUNCHER_PATH, default /usr/bin:/bin: the system interpreter,
#              no .venv) and an empty HOME, under the sampler (peak memory, peak disk of work and install
#              separately), limit 90 min. It downloads the kit itself: that archive must hash to the verified
#              SHA256SUMS line. Its install is the one Linux build of the gate: smoke.sh linux and smoke.sh race
#              (FO2_EXE set to its fo2.x86_64) and smoke.sh installed run on it, and its work tree is compared.
#              The AppImage mounts itself when FUSE is usable, else --appimage-extract-and-run is used (reported).
#   launcher_update_check  the verified AppImage with `--check-update --channel nightly --release <tag>` must exit 0
#              AND print exactly `update: none (same commit)` (`--check-update` exits 0 for every completed check, so
#              "update: unavailable (...)" is a FAIL). The Windows exe gets the same check under Wine (a gap step)
#   wine       the Windows launcher exe's --version and --self-check under Wine; then the Windows kit's python.exe
#              -I fo2build.py under an isolated WINEPREFIX, limit 6 h; then smoke.sh win64 and smoke.sh installed
#              on the installed FlatOut2.exe; smoke.sh race under Wine is a "gap" step (reported, not blocking: the
#              trace path is a Unix path, see NOTES-G.md). A headless install under Wine is not done yet.
#   compare    tools/release/gate_compare.py on the two work folders' build/gen and build/include (counts only);
#              anything unexplained fails
#   game       the game folder is unchanged (file list, sizes and times) after the whole run
# report.txt in the run directory (it stays local: it names no game content, but nothing is uploaded anywhere):
# pass/fail per step, times, peak memory and disk, the verified SHA256SUMS digest. Exit code 0 only if every
# blocking step passed. GATE_SKIP_WINE=1 skips the wine step and the comparison (a partial gate: the report says so
# and the exit code is 3). The Python on GATE_LAUNCHER_PATH needs capstone and pefile, as for a player; the report records
# the interpreter the launcher will find (resolved path, version, venv or not, capstone and pefile versions) and, whenever
# it is a venv, the line "player prerequisite emulated by a venv" (no system packages are installed for the gate).
# The close sets GATE_BASE=/home/lukas/gate-runs (a real disk) and GATE_LAUNCHER_PATH=<repo>/.venv/bin:/usr/bin:/bin. GATE_LINUX_LIMIT / GATE_WINE_LIMIT are the build limits in seconds. GATE_MIN_FREE_GB
# (default 60) is the free disk space required at the start.
set -uo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/gate_lib.sh"
source "$(dirname "${BASH_SOURCE[0]}")/sums_check.sh"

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
api_get() { curl -fsS --proto '=https' -A "$UA" "https://api.github.com/repos/$slug/$1"; }
# deref_tag <tag>: the commit a Git tag points at (an annotated tag is followed once), or fails
deref_tag() {
    local ref sha
    ref=$(api_get "git/ref/tags/$1") || return 1
    sha=$(jq -r '.object.sha' <<< "$ref")
    if [[ $(jq -r '.object.type' <<< "$ref") == tag ]]; then
        sha=$(api_get "git/tags/$sha" | jq -r '.object.sha') || return 1
    fi
    [[ $sha =~ ^[0-9a-f]{40}$ ]] || return 1
    printf '%s\n' "$sha"
}
# fetch_release <tag> <set name> <asset count>: the published prerelease <tag> with exactly that many assets, each downloaded
# into dl/<set>/<name>.d/ and hard-linked into <set>/ (the set's directory)
fetch_release() {
    local rtag=$1 set=$2 want=$3 rapi name
    local -a rnames
    rapi=$(api_get "releases/tags/$rtag") || { line "FAIL  download: no release $rtag"; finish 1; }
    jq -e '.prerelease == true and .draft == false' <<< "$rapi" >/dev/null || { line "FAIL  download: $rtag is not a published prerelease"; finish 1; }
    mapfile -t rnames < <(jq -r '.assets[].name' <<< "$rapi")
    ((${#rnames[@]} == want)) || { line "FAIL  download: $rtag has ${#rnames[@]} assets, not $want"; finish 1; }
    mkdir "$G/dl/$set" "$G/$set"
    for name in "${rnames[@]}"; do
        [[ $name =~ ^[A-Za-z0-9._+-]+$ ]] || { line "FAIL  download: odd asset name"; finish 1; }
        mkdir "$G/dl/$set/$name.d"
        curl -fsSL --proto '=https' --proto-redir '=https' -A "$UA" -o "$G/dl/$set/$name.d/$name" "$repo_url/releases/download/$rtag/$name" \
            || { line "FAIL  download: $name"; finish 1; }
        ln "$G/dl/$set/$name.d/$name" "$G/$set/$name"
    done
}
mkdir "$G/dl"
fetch_release "$tag" assets 2
[[ $(find "$G/assets" -mindepth 1 -printf '%f\n' | LC_ALL=C sort) == "$(printf '%s\n' "${SUMS_LAUNCHERS[@]}" | LC_ALL=C sort)" ]] \
    || { line "FAIL  download: the player release is not exactly the two launchers"; finish 1; }
line "PASS  download of the player release (2 assets)"

# the commit the tag points at, independent of the files
sha=$(deref_tag "$tag") || { line "FAIL  tag lookup: no commit"; finish 1; }
echo "commit: $sha" >> "$report"
kit_tag=kit-$sha
[[ $(deref_tag "$kit_tag") == "$sha" ]] || { line "FAIL  tag lookup: $kit_tag does not point at $sha"; finish 1; }
fetch_release "$kit_tag" kit 10
line "PASS  download of $kit_tag (10 assets)"
echo "kit release: $kit_tag" >> "$report"

# ---- verify: names first, then the hashes over a union of both sets (SHA256SUMS lists the nine kit files and the launchers)
mkdir "$G/union"
for f in "$G"/assets/* "$G"/kit/*; do ln "$f" "$G/union/${f##*/}"; done
check sums_names sums_validate "$G/kit/SHA256SUMS"
check sha256sum_c bash -c 'cd "$1" && sha256sum --strict -c SHA256SUMS' _ "$G/union"
check promote_check bash "$root/tools/release/promote_check.sh" "$G/assets" "$G/kit" "$tag" "$sha"
digest=$(sha256sum "$G/kit/SHA256SUMS" | cut -d' ' -f1)
line "SHA256SUMS digest (of $kit_tag): $digest"

# ---- the archives: check_kit (reads, never executes), then one empty directory per kit
cd "$G" || exit 2
check check_kit_linux python3 -I "$root/tools/release/check_kit.py" "$G/kit/fo2-kit-linux-x64.tar.zst"
check check_kit_win python3 -I "$root/tools/release/check_kit.py" "$G/kit/fo2-kit-win-x64.zip"
mkdir "$G/linux" "$G/linux/data" "$G/linux/home" "$G/wine" "$G/wine/kit" "$G/wine/work" "$G/wine/out"
check extract_win unzip -q "$G/kit/fo2-kit-win-x64.zip" -d "$G/wine/kit"
wk=$G/wine/kit
# ---- Linux: the player's path. Absolute paths, taken before anything changes directory ($G, $game, $root are absolute).
launcher_name=FlatOut2Recomp-Launcher-x86_64.AppImage
launcher=$G/linux/$launcher_name
ld=$G/linux/data    # --data-dir: <ld>/data/{work,install,kits}, <ld>/cache/downloads/<tag>/
check launcher_copy gate_copy_verified "$G/assets/$launcher_name" "$launcher" "$(gate_sums_hash "$G/kit/SHA256SUMS" "$launcher_name")"
chmod +x -- "$launcher"
launch=("$launcher")
if gate_fuse_usable; then
    line "INFO  the AppImage mounts itself (FUSE is usable)"
else
    launch+=(--appimage-extract-and-run)
    line "INFO  FUSE is not usable here: the AppImage runs with --appimage-extract-and-run"
fi
lpath=${GATE_LAUNCHER_PATH:-/usr/bin:/bin}
lenv=(env -i "PATH=$lpath" "HOME=$G/linux/home" "LANG=C.UTF-8")
# the interpreter the launcher will find (the same env -i environment, python3 -I from that PATH); it needs capstone and pefile
check linux_python gate_python_identity "$lpath" "$G/linux/home"
while IFS= read -r l; do line "python: $l"; done < "$G/logs/linux_python.log"
check launcher_version "${lenv[@]}" "${launch[@]}" --version
line "launcher: $(head -n 1 "$G/logs/launcher_version.log")"
# the launcher's own update check against the nightly: the same commit, so "none (same commit)"; anything else (an
# "unavailable" included, which also exits 0) fails
check launcher_update_check gate_update_check "${lenv[@]}" "${launch[@]}" --check-update --channel nightly --release "$tag" \
    --data-dir "$G/linux/check-data"
line "update check: $(head -n 1 "$G/logs/launcher_update_check.log")"
step linux_build blocking "${GATE_LINUX_LIMIT:-5400}" "$ld/data/work:$ld/data/install" - -- \
    "${lenv[@]}" "${launch[@]}" --headless-install --channel nightly --release "$tag" --game "$game" --data-dir "$ld"
lwork=$ld/data/work
linst=$ld/data/install
check launcher_kit_hash gate_check_kit_download "$G/kit/SHA256SUMS" "$ld/cache/downloads" "$tag" fo2-kit-linux-x64.tar.zst
line "$(tail -n 1 "$G/logs/launcher_kit_hash.log")"
[[ -x $linst/fo2.x86_64 ]] || { line "FAIL  the launcher's install has no fo2.x86_64"; finish 1; }
export FO2_GAME_DIR=$game
FO2_EXE=$linst/fo2.x86_64 step linux_smoke blocking 600 - - -- bash "$root/tools/recomp/smoke.sh" linux "$game"
FO2_EXE=$linst/fo2.x86_64 step linux_race blocking 900 - - -- bash "$root/tools/recomp/smoke.sh" race "$game"
step linux_installed blocking 600 - - -- bash "$root/tools/recomp/smoke.sh" installed "$linst" "$game"

# ---- Wine
partial=0
if [[ $skip_wine == 1 ]]; then
    line "SKIP  wine, compare (GATE_SKIP_WINE=1): the gate is partial"
    partial=1
else
    export WINEPREFIX=$G/wineprefix WINEDEBUG=-all WINEARCH=win64
    check wine_prefix env WINEDLLOVERRIDES="mscoree,mshtml=d" wine wineboot -i
    # the Windows launcher itself (a checked copy; the assets stay as downloaded)
    wl=$G/wine/FlatOut2Recomp-Launcher-x86_64.exe
    check wine_launcher_copy gate_copy_verified "$G/assets/FlatOut2Recomp-Launcher-x86_64.exe" "$wl" \
        "$(gate_sums_hash "$G/kit/SHA256SUMS" FlatOut2Recomp-Launcher-x86_64.exe)"
    check wine_launcher_version timeout 180 env WINEDLLOVERRIDES="mscoree,mshtml=d" wine "$wl" --version
    line "wine launcher: $(head -n 1 "$G/logs/wine_launcher_version.log" | tr -d '\r')"
    # should-have: the exe's update check under Wine (a gap step: reported, not blocking)
    if gate_update_check timeout 180 env WINEDLLOVERRIDES="mscoree,mshtml=d" wine "$wl" --check-update --channel nightly --release "$tag" \
        > "$G/logs/wine_launcher_update_check.log" 2>&1; then
        line "PASS  wine_launcher_update_check"
    else
        line "GAP   wine_launcher_update_check (not blocking): $(head -n 1 "$G/logs/wine_launcher_update_check.log")"
    fi
    check wine_launcher_self_check timeout 180 env WINEDLLOVERRIDES="mscoree,mshtml=d" wine "$wl" --self-check
    wpy=$wk/tools/python/python.exe
    [[ -f $wpy ]] || { line "FAIL  no python.exe in the Windows kit"; finish 1; }
    w() { winepath -w "$1" 2>/dev/null | tr -d '\r'; }
    step wine_build blocking "${GATE_WINE_LIMIT:-21600}" "$G/wine/work:$G/wine/out" "WINEPREFIX=$WINEPREFIX" -- \
        env WINEDLLOVERRIDES="mscoree,mshtml=d" wine "$wpy" -I "$(w "$wk/tools/release/fo2build.py")" \
            --game "$(w "$game")" --work "$(w "$G/wine/work")" --out "$(w "$G/wine/out")"
    [[ -f $G/wine/out/FlatOut2.exe ]] || { line "FAIL  wine_build left no FlatOut2.exe"; finish 1; }
    # The build's wineserver may still be shutting down (the sampler stops what is left of the prefix): wait for it, so the
    # smoke tests start with a clean server (the first gate run failed here after 1 s).
    timeout 60 wineserver -k 2>/dev/null; timeout 120 wineserver -w 2>/dev/null; sleep 2
    FO2_EXE=$G/wine/out/FlatOut2.exe step wine_smoke blocking 900 - - -- bash "$root/tools/recomp/smoke.sh" win64 "$game"
    FO2_WINE=1 FO2_EXE=$G/wine/out/FlatOut2.exe step wine_race gap 1800 - - -- bash "$root/tools/recomp/smoke.sh" race "$game"
    step wine_installed blocking 900 - - -- bash "$root/tools/recomp/smoke.sh" installed "$G/wine/out" "$game"
    wineserver -k >/dev/null 2>&1 || true

    # ---- the two work folders' generated files
    check compare python3 -I "$root/tools/release/gate_compare.py" "$lwork" "$G/wine/work" --names "$G/compare-names.txt"
    line "$(grep '^compare:' "$G/logs/compare.log")"
fi

# ---- the game folder
if [[ $(snapshot) == "$game_before" ]]; then line "PASS  game folder unchanged"; else line "FAIL  game folder changed"; finish 1; fi
((partial)) && finish 3
finish 0
