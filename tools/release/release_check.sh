#!/usr/bin/env bash
# Check a release's two downloaded sets (release layout 2): the player release vX.Y.Z and the kit release kit-<commit>.
#
#   tools/release/release_check.sh <player dir> <kit dir> <tag vX.Y.Z> <full commit sha> [--require-signature]
#
# <player dir> is the player release's assets, <kit dir> is kit-<sha>'s. Checks, each failing with a message and exit
# code 1:
#   - the player dir holds exactly the two launchers, regular files, no SHA256SUMS; both non-empty; the AppImage starts
#     with the ELF magic and the AppImage type-2 magic (bytes 8-10 "AI\x02"); the .exe starts with "MZ" and its PE
#     machine is x86-64 (0x8664)
#   - the kit dir holds exactly the nine kit files and SHA256SUMS (ten assets; the FFmpeg source archive by pattern
#     ffmpeg-*.tar.xz), plus SHA256SUMS.minisig (eleven) when the release is signed; regular files only
#   - SHA256SUMS passes tools/release/sums_check.sh (plain names, no duplicates) and lists exactly the eleven names (the
#     nine kit files and the two launchers); every kit file matches its line in the kit dir, each launcher its line in
#     the player dir
#   - both external manifests: git_commit equals the full sha, dry_run is false, platform is right
#   - the manifest.json and LICENSES.txt inside each archive are byte-identical to the external ones
#   - the signature: with --require-signature SHA256SUMS.minisig must exist and `minisign -V` must accept it over the exact
#     bytes of SHA256SUMS with the public key tools/release/minisign.pub (FO2_MINISIGN_PUB overrides the key file: tests);
#     no `minisign` in PATH is then exit 2, never a pass. Without the flag a present .minisig is verified when `minisign`
#     exists and skipped with a message otherwise; an absent one is fine (a draft before signing, the gate).
# The old single-directory layout (layout 1, everything in one release) is a usage-level rejection with "layout 1 is not
# supported". The tag must be vX.Y.Z.
# On success the last line is
#   release_check: ok: <tag>, commit <sha>, SHA256SUMS digest <d>, player assets 2, kit assets <10|11>, signature <verified|not present|not checked>
# The files are untrusted data: nothing in them is executed; archives are only read member by member to stdout.
# Used by tools/release/gate.sh and tools/release/publish.sh (dev and maintainer only). Exit code 2: usage.
set -uo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
# shellcheck source=tools/release/sums_check.sh
source "$here/sums_check.sh"

require_sig=0
if [[ ${5:-} == --require-signature ]]; then
    require_sig=1
    set -- "${@:1:4}"
fi
[[ $# -eq 4 ]] || { echo "usage: $0 <player dir> <kit dir> <tag vX.Y.Z> <full commit sha> [--require-signature]" >&2; exit 2; }
player=$1 kit=$2 tag=$3 sha=$4
fail=0
bad() { echo "release_check: FAIL: $*" >&2; fail=1; }

[[ $sha =~ ^[0-9a-f]{40}$ ]] || { echo "release_check: not a full lowercase commit sha: $sha" >&2; exit 2; }
[[ $tag =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "release_check: not a release tag vX.Y.Z: $tag" >&2; exit 2; }
for d in "$player" "$kit"; do
    [[ -d $d && ! -L $d ]] || { echo "release_check: not a directory: $d" >&2; exit 2; }
done
minisign_pub=${FO2_MINISIGN_PUB:-$here/minisign.pub}
if ((require_sig)); then
    command -v minisign >/dev/null || { echo "release_check: --require-signature needs minisign in PATH (no verifier, no pass)" >&2; exit 2; }
    [[ -f $minisign_pub ]] || { echo "release_check: no public key file: $minisign_pub" >&2; exit 2; }
fi
for tool in jq sha256sum tar zstd unzip cmp od; do
    command -v "$tool" >/dev/null || { echo "release_check: needs $tool" >&2; exit 2; }
done
player=$(cd -- "$player" && pwd) kit=$(cd -- "$kit" && pwd)
[[ $player != "$kit" ]] || { echo "release_check: the player dir and the kit dir are the same: layout 1 is not supported" >&2; exit 2; }

# 1. the two sets, exactly
listing() { find "$1" -mindepth 1 -printf '%y %P\n' | LC_ALL=C sort; }
mapfile -t found_player < <(listing "$player")
for entry in "${found_player[@]}"; do
    type=${entry%% *} name=${entry#* }
    [[ $type == f ]] || { bad "not a regular file in the player dir: $name"; continue; }
    ok=0
    for f in "${SUMS_LAUNCHERS[@]}"; do [[ $name == "$f" ]] && ok=1; done
    ((ok)) || bad "unexpected asset in the player dir: $name"
done
for f in "${SUMS_LAUNCHERS[@]}"; do
    [[ -f $player/$f && ! -L $player/$f ]] || bad "missing launcher in the player dir: $f"
done

ffmpeg=
has_sig=0
mapfile -t found_kit < <(listing "$kit")
for entry in "${found_kit[@]}"; do
    type=${entry%% *} name=${entry#* }
    [[ $type == f ]] || { bad "not a regular file in the kit dir: $name"; continue; }
    if [[ $name =~ $SUMS_FFMPEG_RE ]]; then
        [[ -z $ffmpeg ]] && ffmpeg=$name || bad "a second FFmpeg source archive: $name"
        continue
    fi
    [[ $name == SHA256SUMS ]] && continue
    [[ $name == SHA256SUMS.minisig ]] && { has_sig=1; continue; }
    ok=0
    for f in "${SUMS_KIT_FIXED[@]}"; do [[ $name == "$f" ]] && ok=1; done
    ((ok)) || bad "unexpected asset in the kit dir: $name"
done
[[ -n $ffmpeg ]] || bad "missing the FFmpeg source archive (ffmpeg-*.tar.xz) in the kit dir"
kit_files=("${SUMS_KIT_FIXED[@]}")
[[ -n $ffmpeg ]] && kit_files+=("$ffmpeg")
for f in "${kit_files[@]}" SHA256SUMS; do
    [[ -f $kit/$f && ! -L $kit/$f ]] || bad "missing asset in the kit dir: $f"
done
((require_sig && !has_sig)) && bad "SHA256SUMS.minisig is missing (--require-signature)"
((has_sig)) && { [[ -f $kit/SHA256SUMS.minisig && ! -L $kit/SHA256SUMS.minisig && -s $kit/SHA256SUMS.minisig ]] || bad "SHA256SUMS.minisig is not a non-empty regular file"; }
((fail)) && exit 1

# 1b. the launcher files: non-empty, and the right kind of executable (only the first bytes are read)
bytes_of() {   # <file> <offset> <count> -> lowercase hex
    od -An -tx1 -v -j "$2" -N "$3" -- "$1" 2>/dev/null | tr -d ' \n'
}
for f in "${SUMS_LAUNCHERS[@]}"; do
    [[ -s $player/$f ]] || bad "$f is empty"
done
if [[ -s $player/FlatOut2Recomp-Launcher-x86_64.AppImage ]]; then
    f=$player/FlatOut2Recomp-Launcher-x86_64.AppImage
    [[ $(bytes_of "$f" 0 4) == 7f454c46 ]] || bad "FlatOut2Recomp-Launcher-x86_64.AppImage does not start with the ELF magic"
    [[ $(bytes_of "$f" 8 3) == 414902 ]] || bad "FlatOut2Recomp-Launcher-x86_64.AppImage does not carry the AppImage type-2 magic (AI\\x02 at byte 8)"
fi
if [[ -s $player/FlatOut2Recomp-Launcher-x86_64.exe ]]; then
    f=$player/FlatOut2Recomp-Launcher-x86_64.exe
    [[ $(bytes_of "$f" 0 2) == 4d5a ]] || bad "FlatOut2Recomp-Launcher-x86_64.exe does not start with MZ"
    le=$(bytes_of "$f" 60 4)   # e_lfanew, little endian
    if [[ $le =~ ^[0-9a-f]{8}$ ]]; then
        off=$((16#${le:6:2}${le:4:2}${le:2:2}${le:0:2}))
        [[ $(bytes_of "$f" "$off" 6) == 504500006486 ]] || bad "FlatOut2Recomp-Launcher-x86_64.exe is not a PE file for x86-64 (machine 0x8664)"
    else
        bad "FlatOut2Recomp-Launcher-x86_64.exe has no PE header"
    fi
fi
((fail)) && exit 1

# 2. SHA256SUMS: valid names, exactly the eleven, then the hashes of both directories
sums=$kit/SHA256SUMS
out=$(sums_validate "$sums" 2>&1) || { bad "$out"; exit 1; }
sums_expect_exact "$sums" "${kit_files[@]}" "${SUMS_LAUNCHERS[@]}" 2>/dev/null \
    || bad "SHA256SUMS does not list exactly the eleven files (nine kit files, two launchers)"
((fail)) && exit 1
sums_check_dir "$sums" "$kit" "${kit_files[@]}" 2>/dev/null || bad "a kit file does not match SHA256SUMS (hash does not match)"
sums_check_dir "$sums" "$player" "${SUMS_LAUNCHERS[@]}" 2>/dev/null || bad "a launcher does not match SHA256SUMS (hash does not match)"
((fail)) && exit 1

# 3. the external manifests
for platform in linux-x64 win-x64; do
    m=$kit/fo2-kit-$platform-manifest.json
    jq -e --arg sha "$sha" --arg platform "$platform" \
        '.git_commit == $sha and .platform == $platform and (.dry_run == false)' "$m" >/dev/null 2>&1 \
        || bad "fo2-kit-$platform-manifest.json: git_commit is not $sha, wrong platform, or dry_run is not false"
done

# 4. manifests and licences inside the archives equal the external ones
cmp_member() {   # <label> <external file> <command that writes the member to stdout...>
    local label=$1 ext=$2
    shift 2
    "$@" 2>/dev/null | cmp -s - "$ext" || bad "$label differs from ${ext##*/} (or is missing)"
}
cmp_member "manifest.json in the Linux archive" "$kit/fo2-kit-linux-x64-manifest.json" \
    tar --zstd -xOf "$kit/fo2-kit-linux-x64.tar.zst" manifest.json
cmp_member "LICENSES.txt in the Linux archive" "$kit/fo2-kit-linux-x64-LICENSES.txt" \
    tar --zstd -xOf "$kit/fo2-kit-linux-x64.tar.zst" LICENSES.txt
cmp_member "manifest.json in the Windows archive" "$kit/fo2-kit-win-x64-manifest.json" \
    unzip -p "$kit/fo2-kit-win-x64.zip" manifest.json
cmp_member "LICENSES.txt in the Windows archive" "$kit/fo2-kit-win-x64-LICENSES.txt" \
    unzip -p "$kit/fo2-kit-win-x64.zip" LICENSES.txt

# 5. the signature, over the exact bytes of SHA256SUMS (the trusted comment is not looked at)
sig_state="not present"
if ((has_sig)); then
    if command -v minisign >/dev/null; then
        verify_out=$(minisign -V -p "$minisign_pub" -m "$sums" -x "$kit/SHA256SUMS.minisig" -q 2>&1) \
            && sig_state=verified || bad "SHA256SUMS.minisig does not verify against $(basename "$minisign_pub"): $verify_out"
    else
        echo "release_check: minisign is not installed: the signature is NOT checked (use --require-signature to make that an error)" >&2
        sig_state="not checked"
    fi
fi

((fail)) && exit 1
digest=$(sums_digest "$sums")
echo "release_check: ok: $tag, commit $sha, SHA256SUMS digest $digest, player assets ${#SUMS_LAUNCHERS[@]}, kit assets $((${#kit_files[@]} + 1 + has_sig)), signature $sig_state"
