#!/usr/bin/env bash
# Small functions of gate.sh that can be tested without the game (tests/test_gate_tools.py). Sourced, never run.

# gate_sums_hash <SHA256SUMS> <name>: the hash of the one line that names <name>; fails on none or several.
gate_sums_hash() {
    local sums=$1 name=$2 hashes
    mapfile -t hashes < <(awk -v n="$name" 'length($1) == 64 && $2 == n { print $1 }' "$sums")
    [[ ${#hashes[@]} == 1 && ${hashes[0]} =~ ^[0-9a-f]{64}$ ]] || { echo "SHA256SUMS has no single line for $name" >&2; return 1; }
    printf '%s\n' "${hashes[0]}"
}

# gate_check_kit_download <SHA256SUMS> <launcher downloads dir> <tag> <asset name>: the file the launcher downloaded
# (<downloads dir>/<tag>/<release identity>/<name>, exactly one) is a regular file and hashes to the verified SHA256SUMS line.
gate_check_kit_download() {
    local sums=$1 downloads=$2 tag=$3 name=$4 want got file found=()
    want=$(gate_sums_hash "$sums" "$name") || return 1
    while IFS= read -r -d '' file; do found+=("$file"); done < <(find "$downloads/$tag" -mindepth 2 -maxdepth 2 -name "$name" -print0 2>/dev/null)
    [[ ${#found[@]} == 1 ]] || { echo "expected one downloaded $name under $downloads/$tag, found ${#found[@]}" >&2; return 1; }
    file=${found[0]}
    [[ -f $file && ! -L $file ]] || { echo "the launcher's $name is not a regular file" >&2; return 1; }
    got=$(sha256sum -- "$file" | cut -d' ' -f1)
    [[ $got == "$want" ]] || { echo "the launcher's $name hashes to $got, SHA256SUMS says $want" >&2; return 1; }
    echo "the launcher's $name matches SHA256SUMS ($want)"
}

# gate_fuse_usable: an AppImage can mount itself (the device and a fusermount are there).
gate_fuse_usable() {
    [[ -c /dev/fuse && -r /dev/fuse && -w /dev/fuse ]] && { command -v fusermount3 >/dev/null || command -v fusermount >/dev/null; }
}

# gate_copy_verified <source> <destination> <sha256>: a private copy, checked, for chmod +x (the assets stay as downloaded).
gate_copy_verified() {
    local src=$1 dst=$2 want=$3
    cp -- "$src" "$dst" && [[ $(sha256sum -- "$dst" | cut -d' ' -f1) == "$want" ]] || { echo "copy of $src differs" >&2; return 1; }
}
