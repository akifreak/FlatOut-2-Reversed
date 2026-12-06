#!/usr/bin/env bash
# Development helper: regenerate tools/recomp/patches/0003-win64-host.patch from the edits made in build/src
# (the base is upstream plus every patch numbered below 0003).
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd); cd "$root"
base=$(mktemp -d); trap 'rm -rf "$base"' EXIT
cp -a external/flatout2-portmaster/runtime external/flatout2-portmaster/third_party "$base/"
for p in tools/recomp/patches/000[12]-*.patch; do patch -s -d "$base" -p1 < "$p"; done
out=tools/recomp/patches/0003-win64-host.patch
( cd "$root/build/src" && for d in runtime third_party; do diff -ru --exclude='*.orig' --exclude='*.rej' "$base/$d" "$d" || true; done ) |
    sed -E "s#^--- $base/([^\t]*)\t.*#--- a/\1#; s#^\+\+\+ ([^\t]*)\t.*#+++ b/\1#" | grep -v '^diff ' > "$out.tmp"
mv "$out.tmp" "$out"
touch build/src/.patched   # build/src already holds these edits
echo "$out: $(grep -c '^@@' "$out") hunks in $(grep -c '^+++ ' "$out") files"
