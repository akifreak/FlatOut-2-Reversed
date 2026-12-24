#!/usr/bin/env bash
# The release gate: everything that has to hold for a DRAFT release before the maintainer signs and publishes it
# (tools/release/publish.sh). Dev only: it needs the game, a long time and a lot of memory and disk. Never part of a kit.
#
#   tools/release/gate.sh <version X.Y.Z> [game directory]
#
# One fresh directory per invocation, /tmp/opencode/gate/v<version>-<time>/ (GATE_BASE overrides the base). Steps, in
# order; the first failing step ends the run (the report says which):
#   download   the two drafts (release layout 2, docs/release.md) that the dispatch run created: the player draft vX.Y.Z (exactly
#              the two launchers) into assets/ and the kit draft kit-<commit> (exactly 10 assets: the nine kit files and
#              SHA256SUMS; no signature yet, the maintainer signs after the gate) into kit/. Each asset goes into its own
#              new, empty directory first, then is hard-linked into assets/ or kit/. Two sources:
#                default          the dispatch run's artifacts `draft-kit` and `draft-player` (the exact files the workflow
#                                 uploaded into the drafts and compared with them): run found by its title `draft vX.Y.Z`,
#                                 the commit is the run's head_sha; needs the read-only token in
#                                 ~/.config/fo2recomp/github-token (FO2_GITHUB_TOKEN_FILE), scope Actions: read; the token goes
#                                 only to api.github.com, never to the artifact's redirect target
#                GATE_GH_AUTH=1   the drafts themselves through `gh` with the maintainer's own login (drafts are invisible
#                                 without push access); never for the loop
#   verify     the kit's SHA256SUMS passes tools/release/sums_check.sh (plain names), then `sha256sum --strict -c` over a
#              hard-linked union directory of both sets, then release_check.sh assets kit v<version> <commit> (sets,
#              manifests, archives, the AppImage and the exe); the signature is checked by publish.sh, not here
#   check_kit  tools/release/check_kit.py on both archives (in kit/); then the Windows kit extracted into its own empty directory
#   linux      the player's path without the launcher's download (the launcher reads only PUBLISHED releases and cannot see
#              a draft): the hash-verified Linux kit is unpacked and its tools/release/fo2build.py runs under `env -i` with an
#              explicit PATH (GATE_LAUNCHER_PATH, default /usr/bin:/bin: the system interpreter, no .venv) and an empty
#              HOME, under the sampler (peak memory, peak disk of work and install separately), limit 90 min. That build is
#              the one Linux build of the gate: smoke.sh linux and smoke.sh race (FO2_EXE set to its fo2.x86_64) and
#              smoke.sh installed run on it, and its work tree is compared. The verified AppImage's --version runs too
#              (it mounts itself when FUSE is usable, else --appimage-extract-and-run is used; reported).
#              NOT covered here: the launcher's own download/verify/update path (publish.sh runs `--check-update` on the
#              published AppImage; the launcher's tests cover the rest)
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
# the interpreter the builder will find (resolved path, version, venv or not, capstone and pefile versions) and, whenever
# it is a venv, the line "player prerequisite emulated by a venv" (no system packages are installed for the gate).
# The close sets GATE_BASE=/home/lukas/gate-runs (a real disk) and GATE_LAUNCHER_PATH=<repo>/.venv/bin:/usr/bin:/bin. GATE_LINUX_LIMIT / GATE_WINE_LIMIT are the build limits in seconds. GATE_MIN_FREE_GB
# (default 60) is the free disk space required at the start.
set -uo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/gate_lib.sh"
source "$(dirname "${BASH_SOURCE[0]}")/sums_check.sh"

version=${1:?usage: gate.sh <version X.Y.Z> [game directory]}
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "not a version X.Y.Z: $version" >&2; exit 2; }
tag=v$version
use_gh=${GATE_GH_AUTH:-0}
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
game=${2:-${FO2_GAME_DIR:-$root/assets/FlatOut2}}
[[ -f $game/FlatOut2.exe && -f $game/data.bfs ]] || { echo "not a game folder: $game" >&2; exit 2; }
game=$(realpath -- "$game")
for tool in curl jq sha256sum tar zstd unzip python3 gamescope; do
    command -v "$tool" >/dev/null || { echo "gate: needs $tool" >&2; exit 2; }
done
[[ $use_gh != 1 ]] || command -v gh >/dev/null || { echo "gate: GATE_GH_AUTH=1 needs gh" >&2; exit 2; }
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
api_url=https://api.github.com/repos/$slug
token_file=${FO2_GITHUB_TOKEN_FILE:-$HOME/.config/fo2recomp/github-token}
# api_get <path>: an authenticated read of api.github.com only (the token is passed on curl's stdin, never in argv or logs)
api_get() {
    local token
    token=$(< "$token_file") || return 1
    [[ $token =~ ^[A-Za-z0-9_-]+$ ]] || return 1
    printf 'header = "Authorization: Bearer %s"\n' "$token" | curl -fsS --proto '=https' -A "$UA" -K - "$api_url/$1"
}
# artifact_dir <run id> <artifact name> <dest dir>: downloads the artifact's zip (the API answers with a redirect; the
# target gets no Authorization header) and unzips it into the new empty <dest dir>
artifact_dir() {
    local run=$1 name=$2 dest=$3 meta url loc token hdr zip
    meta=$(api_get "actions/runs/$run/artifacts?per_page=100") || return 1
    url=$(jq -r --arg n "$name" '[.artifacts[] | select(.name == $n and .expired == false)] | if length == 1 then .[0].archive_download_url else empty end' <<< "$meta")
    [[ $url =~ ^https://api\.github\.com/repos/[A-Za-z0-9._-]+/[A-Za-z0-9._-]+/actions/artifacts/[0-9]+/zip$ ]] || return 1
    token=$(< "$token_file") || return 1
    [[ $token =~ ^[A-Za-z0-9_-]+$ ]] || return 1
    hdr=$(printf 'header = "Authorization: Bearer %s"\n' "$token" | curl -sS --proto '=https' -A "$UA" -K - -D - -o /dev/null "$url") || return 1
    loc=$(tr -d '\r' <<< "$hdr" | sed -n 's/^[Ll]ocation: //p' | head -n 1)
    [[ $loc == https://* ]] || return 1
    mkdir -p -- "$dest.zip.d" "$dest"
    zip=$dest.zip.d/artifact.zip
    curl -fsSL --proto '=https' --proto-redir '=https' -A "$UA" -o "$zip" "$loc" || return 1
    unzip -q "$zip" -d "$dest"
}
# fetch_set_artifacts: both sets from the dispatch run's artifacts. Sets sha (the run's head_sha) and run_id.
fetch_set_artifacts() {
    local runs
    runs=$(api_get "actions/workflows/release.yml/runs?event=workflow_dispatch&status=success&per_page=100") \
        || { line "FAIL  download: the workflow runs could not be read (token file $token_file?)"; finish 1; }
    run_id=$(jq -r --arg t "draft v$version" '[.workflow_runs[] | select(.display_title == $t and .head_branch == "main" and .conclusion == "success")]
        | sort_by(.created_at) | last | .id // empty' <<< "$runs")
    sha=$(jq -r --arg t "draft v$version" '[.workflow_runs[] | select(.display_title == $t and .head_branch == "main" and .conclusion == "success")]
        | sort_by(.created_at) | last | .head_sha // empty' <<< "$runs")
    [[ $run_id =~ ^[0-9]+$ && $sha =~ ^[0-9a-f]{40}$ ]] || { line "FAIL  download: no successful dispatch run titled 'draft v$version' on main"; finish 1; }
    echo "source: artifacts of run $run_id (draft v$version), commit $sha" >> "$report"
    local pair set art dir
    for pair in assets:draft-player kit:draft-kit; do
        set=${pair%%:*} art=${pair##*:}
        mkdir -p "$G/dl/$set" "$G/$set"
        artifact_dir "$run_id" "$art" "$G/dl/$set/artifact" || { line "FAIL  download: artifact $art of run $run_id"; finish 1; }
        link_set "$set" "$G/dl/$set/artifact"
    done
}
# link_set <set> <dir>: every regular file of <dir> (each name plain) is hard-linked into $G/<set>/, anything else fails
link_set() {
    local set=$1 dir=$2 f name
    for f in "$dir"/* "$dir"/.[!.]*; do
        [[ -e $f || -L $f ]] || continue
        name=${f##*/}
        [[ -f $f && ! -L $f && $name =~ ^[A-Za-z0-9_+][A-Za-z0-9._+-]*$ ]] || { line "FAIL  download: unexpected entry in the $set set: $name"; finish 1; }
        ln "$f" "$G/$set/$name"
    done
}
# fetch_set_gh: the two drafts through the maintainer's own gh login (GATE_GH_AUTH=1)
fetch_set_gh() {
    local releases pid kid player_json kit_json name aid
    export GH_REPO=$slug
    source "$(dirname "${BASH_SOURCE[0]}")/release_lib.sh"
    releases=$(rl_releases) || { line "FAIL  download: the release list could not be read through gh"; finish 1; }
    pid=$(rl_release_id "$releases" "$tag" true) || { line "FAIL  download: no single draft $tag"; finish 1; }
    player_json=$(rl_api "repos/$slug/releases/$pid") || { line "FAIL  download: the draft $tag could not be read"; finish 1; }
    sha=$(jq -r '.target_commitish' <<< "$player_json")
    [[ $sha =~ ^[0-9a-f]{40}$ ]] || { line "FAIL  download: the draft $tag does not target a full commit"; finish 1; }
    kid=$(rl_release_id "$releases" "kit-$sha" true) || { line "FAIL  download: no single draft kit-$sha"; finish 1; }
    kit_json=$(rl_api "repos/$slug/releases/$kid") || { line "FAIL  download: the draft kit-$sha could not be read"; finish 1; }
    echo "source: gh drafts $tag and kit-$sha" >> "$report"
    local pair set json
    for pair in assets:"$player_json" kit:"$kit_json"; do
        set=${pair%%:*} json=${pair#*:}
        mkdir -p "$G/dl/$set" "$G/$set"
        while IFS=$'\t' read -r aid name; do
            [[ $name =~ ^[A-Za-z0-9_+][A-Za-z0-9._+-]*$ && $aid =~ ^[0-9]+$ ]] || { line "FAIL  download: odd asset"; finish 1; }
            mkdir "$G/dl/$set/$name.d"
            rl_download_asset "$aid" "$G/dl/$set/$name.d/$name" || { line "FAIL  download: $name"; finish 1; }
            ln "$G/dl/$set/$name.d/$name" "$G/$set/$name"
        done < <(jq -r '.assets[] | [.id, .name] | @tsv' <<< "$json")
    done
}
mkdir "$G/dl"
sha= run_id=
if [[ $use_gh == 1 ]]; then fetch_set_gh; else fetch_set_artifacts; fi
[[ $(find "$G/assets" -mindepth 1 -printf '%f\n' | LC_ALL=C sort) == "$(printf '%s\n' "${SUMS_LAUNCHERS[@]}" | LC_ALL=C sort)" ]] \
    || { line "FAIL  download: the player draft is not exactly the two launchers"; finish 1; }
line "PASS  download of the player draft $tag (2 assets)"
echo "commit: $sha" >> "$report"
kit_tag=kit-$sha
(($(find "$G/kit" -mindepth 1 | wc -l) == 10)) || { line "FAIL  download: the kit draft does not have 10 assets"; finish 1; }
line "PASS  download of the kit draft $kit_tag (10 assets)"
echo "kit release: $kit_tag (draft; the signature is added by publish.sh)" >> "$report"

# ---- verify: names first, then the hashes over a union of both sets (SHA256SUMS lists the nine kit files and the launchers)
mkdir "$G/union"
for f in "$G"/assets/* "$G"/kit/*; do ln "$f" "$G/union/${f##*/}"; done
check sums_names sums_validate "$G/kit/SHA256SUMS"
check sha256sum_c bash -c 'cd "$1" && sha256sum --strict -c SHA256SUMS' _ "$G/union"
check release_check bash "$root/tools/release/release_check.sh" "$G/assets" "$G/kit" "$tag" "$sha"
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
ld=$G/linux/data    # <ld>/data/{work,install}: the builder's work and output folders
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
# The launcher reads only published releases: it cannot download the draft. What it would do with the kit is done here
# with the hash-verified kit: unpack it and run its builder under the same clean environment (publish.sh runs the
# launcher's --check-update on the published AppImage).
mkdir "$G/linux/kit"
check extract_linux tar --zstd -xf "$G/kit/fo2-kit-linux-x64.tar.zst" -C "$G/linux/kit"
mkdir -p "$ld/data/work" "$ld/data/install"
step linux_build blocking "${GATE_LINUX_LIMIT:-5400}" "$ld/data/work:$ld/data/install" - -- \
    "${lenv[@]}" python3 -I "$G/linux/kit/tools/release/fo2build.py" --game "$game" --work "$ld/data/work" --out "$ld/data/install"
lwork=$ld/data/work
linst=$ld/data/install
[[ -x $linst/fo2.x86_64 ]] || { line "FAIL  the build left no fo2.x86_64"; finish 1; }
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
