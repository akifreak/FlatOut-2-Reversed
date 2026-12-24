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

# gate_python_identity <launcher PATH> <home>: the interpreter the launcher will find, looked up the way it does it (env -i,
# python3 -I from that PATH). Prints its resolved path, version, whether it is a venv and the capstone and pefile versions, and
# for a venv the line "player prerequisite emulated by a venv". Fails when python3 is not found or lacks capstone or pefile.
gate_python_identity() {
    local path=$1 home=$2
    env -i "PATH=$path" "HOME=$home" LANG=C.UTF-8 python3 -I -c '
import os, sys
venv = sys.prefix != sys.base_prefix
print("interpreter " + os.path.realpath(sys.executable) + " (found as " + sys.executable + ")")
print("version " + sys.version.split()[0])
print("venv " + ("yes" if venv else "no"))
rc = 0
for name in ("capstone", "pefile"):
    try:
        module = __import__(name)
        print(name + " " + str(getattr(module, "__version__", "unknown")))
    except ImportError:
        print(name + " missing")
        rc = 1
if venv:
    print("player prerequisite emulated by a venv")
sys.exit(rc)
'
}

# gate_update_check <command...>: the launcher's `--check-update` run. It passes only when the command exits 0 AND prints
# exactly one line, `update: none (same commit)` (carriage returns from Wine are ignored). `--check-update` exits 0 for every
# completed check, so an "update: unavailable (...)" line is a failure here.
gate_update_check() {
    local out rc=0
    out=$("$@" 2>/dev/null) || rc=$?
    out=${out//$'\r'/}
    printf '%s\n' "$out"
    ((rc == 0)) || { echo "the update check exited $rc" >&2; return 1; }
    [[ $out == "update: none (same commit)" ]] || { echo "the update check did not print exactly 'update: none (same commit)'" >&2; return 1; }
}
