#!/usr/bin/env bash
# The one validator for SHA256SUMS files of release layout 2. Sourced, never run:
#
#   source tools/release/sums_check.sh
#
# Every function validates the file's names and its exact membership BEFORE any `sha256sum -c` touches downloaded
# data, so a hostile SHA256SUMS (a path, an option-looking name, a duplicate, a stray line) can never make
# sha256sum read or write anywhere else. Used by release_check.sh, release.yml's draft job, publish.sh and gate.sh.
# Every function prints its complaint on stderr and returns 1 (usage errors return 2).

# The 9 kit files of layout 2 without the FFmpeg source archive (its name carries a version).
SUMS_KIT_FIXED=(
    fo2-kit-linux-x64.tar.zst fo2-kit-win-x64.zip
    fo2-kit-linux-x64-manifest.json fo2-kit-win-x64-manifest.json
    fo2-kit-linux-x64-LICENSES.txt fo2-kit-win-x64-LICENSES.txt
    ffmpeg-linux-x64-config.txt ffmpeg-win-x64-config.txt
)
SUMS_LAUNCHERS=(FlatOut2Recomp-Launcher-x86_64.exe FlatOut2Recomp-Launcher-x86_64.AppImage)
SUMS_FFMPEG_RE='^ffmpeg-[0-9A-Za-z._+-]+\.tar\.xz$'

# sums_validate <SHA256SUMS>: a regular file of lines "<64 lowercase hex>  <name>", names made of [A-Za-z0-9._+-] only,
# not starting with "." or "-", each name once, LF line ends, no blank lines. Prints nothing on success.
sums_validate() {
    local file=$1 line name hash n=0 seen=$'\n'
    [[ -f $file && ! -L $file ]] || { echo "sums_check: not a regular file: $file" >&2; return 1; }
    [[ -s $file ]] || { echo "sums_check: $file is empty" >&2; return 1; }
    [[ $(tail -c 1 -- "$file" | od -An -tx1 | tr -d ' ') == 0a ]] || { echo "sums_check: $file does not end with a newline" >&2; return 1; }
    if LC_ALL=C grep -q $'\r' -- "$file"; then echo "sums_check: $file has CR characters" >&2; return 1; fi
    while IFS= read -r line; do
        n=$((n + 1))
        if [[ ! $line =~ ^([0-9a-f]{64})\ \ ([A-Za-z0-9_+][A-Za-z0-9._+-]*)$ ]]; then
            echo "sums_check: $file line $n is not '<sha256>  <plain name>'" >&2
            return 1
        fi
        hash=${BASH_REMATCH[1]} name=${BASH_REMATCH[2]}
        [[ $name != *..* ]] || { echo "sums_check: $file line $n: odd name" >&2; return 1; }
        if [[ $seen == *$'\n'"$name"$'\n'* ]]; then
            echo "sums_check: $file names $name twice" >&2
            return 1
        fi
        seen+="$name"$'\n'
    done < "$file"
}

# sums_names <SHA256SUMS>: the listed names, sorted, one per line (validates first).
sums_names() {
    sums_validate "$1" || return 1
    sed -n 's/^[0-9a-f]\{64\}  \(.*\)$/\1/p' -- "$1" | LC_ALL=C sort
}

# sums_expect_exact <SHA256SUMS> <name>...: the file lists exactly these names, each once.
sums_expect_exact() {
    local file=$1 got want
    shift
    got=$(sums_names "$file") || return 1
    want=$(printf '%s\n' "$@" | LC_ALL=C sort)
    [[ $got == "$want" ]] || { echo "sums_check: $file does not list exactly the $# expected files" >&2; return 1; }
}

# sums_line <SHA256SUMS> <name>: the hash of the one line for <name>.
sums_line() {
    local file=$1 name=$2 h
    sums_validate "$file" || return 1
    h=$(awk -v n="$name" '$2 == n { print $1 }' "$file")   # validated: at most one line per name
    [[ $h =~ ^[0-9a-f]{64}$ ]] || { echo "sums_check: $file has no line for $name" >&2; return 1; }
    printf '%s\n' "$h"
}

# sums_extract <SHA256SUMS> <out file> <name>...: writes exactly the lines of those names (each must exist) to <out>.
sums_extract() {
    local file=$1 out=$2 name
    shift 2
    sums_validate "$file" || return 1
    : > "$out" || return 1
    for name in "$@"; do
        sums_line "$file" "$name" > /dev/null || return 1
        awk -v n="$name" '$2 == n' "$file" >> "$out"
    done
}

# sums_check_dir <SHA256SUMS> <dir> <name>...: each named file in <dir> is a regular file whose hash is its line. The names
# are looked up one by one in the validated file; sha256sum only ever sees the extracted lines of those names.
sums_check_dir() {
    local file=$1 dir=$2 sub rc
    shift 2
    [[ -d $dir && ! -L $dir ]] || { echo "sums_check: not a directory: $dir" >&2; return 1; }
    sub=$(mktemp) || return 1
    sums_extract "$file" "$sub" "$@" || { rm -f -- "$sub"; return 1; }
    local name
    for name in "$@"; do
        [[ -f $dir/$name && ! -L $dir/$name ]] || { echo "sums_check: $dir/$name is not a regular file" >&2; rm -f -- "$sub"; return 1; }
    done
    (cd -- "$dir" && sha256sum --strict -c "$sub" > /dev/null 2>&1)
    rc=$?
    rm -f -- "$sub"
    ((rc == 0)) || { echo "sums_check: a hash in $dir does not match $file" >&2; return 1; }
}

# sums_digest <file>: the SHA-256 of a file.
sums_digest() { sha256sum -- "$1" | cut -d' ' -f1; }
