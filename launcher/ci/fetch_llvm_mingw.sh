#!/usr/bin/env bash
# Download the llvm-mingw release the kit uses (stage_deps.sh: 20260826, ucrt) into <directory>, check its SHA-256
# (GitHub's asset digest, recorded here) and unpack it. Prints the toolchain root as the last line.
#   fetch_llvm_mingw.sh <directory>
set -Eeuo pipefail
dir=${1:?directory}
release=20260826
name=llvm-mingw-$release-ucrt-ubuntu-22.04-x86_64
sha256=cee8d2ce3da5145ce4dc882e70d0b0719a783d53a99752c60948fc0659975a65
mkdir -p "$dir"
curl --fail --silent --show-error --location --retry 3 \
    "https://github.com/mstorsjo/llvm-mingw/releases/download/$release/$name.tar.xz" -o "$dir/$name.tar.xz"
if ! printf '%s  %s\n' "$sha256" "$dir/$name.tar.xz" | sha256sum --check --status; then
    echo "$name.tar.xz does not match its recorded SHA-256; refusing to unpack it" >&2
    exit 1
fi
tar -xf "$dir/$name.tar.xz" -C "$dir"
echo "$dir/$name"
