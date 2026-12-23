#!/usr/bin/env bash
# Check a nightly's downloaded assets before they are promoted to a stable release.
#
#   tools/release/promote_check.sh <dir> <tag> <full commit sha>
#
# <dir> holds the release's assets and nothing else. Checks, each failing with a message and exit code 1:
#   - exactly the expected set: the eleven files and SHA256SUMS (twelve assets), regular files only, no more, no fewer
#   - the two launcher files are non-empty; the AppImage starts with the ELF magic and the AppImage type-2 magic
#     (bytes 8-10 "AI\x02"); the .exe starts with "MZ" and its PE machine is x86-64 (0x8664)
#   - SHA256SUMS lists exactly the eleven files, and every hash matches (sha256sum -c)
#   - both external manifests: git_commit equals the full sha, dry_run is false, platform is right
#   - the manifest.json and LICENSES.txt inside each archive are byte-identical to the external ones
#     (the same comparison release.yml's publish job makes)
# On success the last line ends with "assets <n>": the size of the verified set including SHA256SUMS. promote.yml
# takes its asset counts from it, so the set is defined only here.
# <tag> must look like nightly-YYYYMMDD-<sha prefix>, and the sha must start with that prefix.
# Used by tools/release/gate.sh (dev) and by .github/workflows/promote.yml. The files are untrusted data: nothing
# in them is executed; archives are only read member by member to stdout. Exit code 2: usage.
set -uo pipefail

[[ $# -eq 3 ]] || { echo "usage: $0 <dir> <tag> <full commit sha>" >&2; exit 2; }
dir=$1 tag=$2 sha=$3
fail=0
bad() { echo "promote_check: FAIL: $*" >&2; fail=1; }

[[ $sha =~ ^[0-9a-f]{40}$ ]] || { echo "promote_check: not a full lowercase commit sha: $sha" >&2; exit 2; }
[[ $tag =~ ^nightly-[0-9]{8}-([0-9a-f]{7,40})$ ]] || { echo "promote_check: not a nightly tag: $tag" >&2; exit 2; }
[[ $sha == "${BASH_REMATCH[1]}"* ]] || bad "tag $tag does not name commit $sha"
[[ -d $dir && ! -L $dir ]] || { echo "promote_check: not a directory: $dir" >&2; exit 2; }
for tool in jq sha256sum tar zstd unzip cmp; do
    command -v "$tool" >/dev/null || { echo "promote_check: needs $tool" >&2; exit 2; }
done
cd -- "$dir" || exit 2

# 1. the asset set
mapfile -t found < <(find . -mindepth 1 -printf '%y %P\n' | LC_ALL=C sort)
ffmpeg=
fixed=(
    fo2-kit-linux-x64.tar.zst fo2-kit-win-x64.zip
    fo2-kit-linux-x64-manifest.json fo2-kit-win-x64-manifest.json
    fo2-kit-linux-x64-LICENSES.txt fo2-kit-win-x64-LICENSES.txt
    ffmpeg-linux-x64-config.txt ffmpeg-win-x64-config.txt
    FlatOut2Recomp-Launcher-x86_64.exe FlatOut2Recomp-Launcher-x86_64.AppImage
)
for entry in "${found[@]}"; do
    type=${entry%% *} name=${entry#* }
    [[ $type == f ]] || { bad "not a regular file: $name"; continue; }
    if [[ $name =~ ^ffmpeg-[0-9A-Za-z._+-]+\.tar\.xz$ ]]; then
        [[ -z $ffmpeg ]] && ffmpeg=$name || bad "a second FFmpeg source archive: $name"
        continue
    fi
    [[ $name == SHA256SUMS ]] && continue
    ok=0
    for f in "${fixed[@]}"; do [[ $name == "$f" ]] && ok=1; done
    ((ok)) || bad "unexpected asset: $name"
done
[[ -n $ffmpeg ]] || bad "missing the FFmpeg source archive (ffmpeg-*.tar.xz)"
expected=("${fixed[@]}")
[[ -n $ffmpeg ]] && expected+=("$ffmpeg")
for f in "${expected[@]}" SHA256SUMS; do
    [[ -f $f && ! -L $f ]] || bad "missing asset: $f"
done
((fail)) && exit 1

# 1b. the launcher files: non-empty, and the right kind of executable (only the first bytes are read)
bytes_of() {   # <file> <offset> <count> -> lowercase hex
    od -An -tx1 -v -j "$2" -N "$3" -- "$1" 2>/dev/null | tr -d ' \n'
}
for f in FlatOut2Recomp-Launcher-x86_64.exe FlatOut2Recomp-Launcher-x86_64.AppImage; do
    [[ -s $f ]] || bad "$f is empty"
done
if [[ -s FlatOut2Recomp-Launcher-x86_64.AppImage ]]; then
    f=FlatOut2Recomp-Launcher-x86_64.AppImage
    [[ $(bytes_of "$f" 0 4) == 7f454c46 ]] || bad "$f does not start with the ELF magic"
    [[ $(bytes_of "$f" 8 3) == 414902 ]] || bad "$f does not carry the AppImage type-2 magic (AI\\x02 at byte 8)"
fi
if [[ -s FlatOut2Recomp-Launcher-x86_64.exe ]]; then
    f=FlatOut2Recomp-Launcher-x86_64.exe
    [[ $(bytes_of "$f" 0 2) == 4d5a ]] || bad "$f does not start with MZ"
    le=$(bytes_of "$f" 60 4)   # e_lfanew, little endian
    if [[ $le =~ ^[0-9a-f]{8}$ ]]; then
        off=$((16#${le:6:2}${le:4:2}${le:2:2}${le:0:2}))
        [[ $(bytes_of "$f" "$off" 6) == 504500006486 ]] || bad "$f is not a PE file for x86-64 (machine 0x8664)"
    else
        bad "$f has no PE header"
    fi
fi
((fail)) && exit 1

# 2. SHA256SUMS: exactly the eleven files, then the hashes
listed=$(sed -n 's/^[0-9a-f]\{64\}  \(.*\)$/\1/p' SHA256SUMS | LC_ALL=C sort)
want=$(printf '%s\n' "${expected[@]}" | LC_ALL=C sort)
[[ $(wc -l < SHA256SUMS) -eq ${#expected[@]} && $listed == "$want" ]] \
    || bad "SHA256SUMS does not list exactly the eleven files"
((fail)) && exit 1
sha256sum --strict -c SHA256SUMS >/dev/null 2>&1 || { sha256sum -c SHA256SUMS >&2; bad "a hash does not match SHA256SUMS"; }

# 3. the external manifests
for platform in linux-x64 win-x64; do
    m=fo2-kit-$platform-manifest.json
    jq -e --arg sha "$sha" --arg platform "$platform" \
        '.git_commit == $sha and .platform == $platform and (.dry_run == false)' "$m" >/dev/null 2>&1 \
        || bad "$m: git_commit is not $sha, wrong platform, or dry_run is not false"
done

# 4. manifests and licences inside the archives equal the external ones
cmp_member() {   # <label> <external file> <command that writes the member to stdout...>
    local label=$1 ext=$2
    shift 2
    "$@" 2>/dev/null | cmp -s - "$ext" || bad "$label differs from $ext (or is missing)"
}
cmp_member "manifest.json in the Linux archive" fo2-kit-linux-x64-manifest.json \
    tar --zstd -xOf fo2-kit-linux-x64.tar.zst manifest.json
cmp_member "LICENSES.txt in the Linux archive" fo2-kit-linux-x64-LICENSES.txt \
    tar --zstd -xOf fo2-kit-linux-x64.tar.zst LICENSES.txt
cmp_member "manifest.json in the Windows archive" fo2-kit-win-x64-manifest.json \
    unzip -p fo2-kit-win-x64.zip manifest.json
cmp_member "LICENSES.txt in the Windows archive" fo2-kit-win-x64-LICENSES.txt \
    unzip -p fo2-kit-win-x64.zip LICENSES.txt

((fail)) && exit 1
digest=$(sha256sum SHA256SUMS | cut -d' ' -f1)
echo "promote_check: ok: $tag, commit $sha, SHA256SUMS digest $digest, assets $((${#expected[@]} + 1))"
