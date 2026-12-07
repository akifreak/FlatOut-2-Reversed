#!/usr/bin/env bash
# Development helper: regenerate one runtime patch from the edits made in build/src.
#   tools/recomp/win64/regen-patch.sh [patch file name]     (default: 0003-win64-host.patch)
# The base is upstream plus every patch that sorts before the named one; build/src must hold exactly that
# plus the edits that belong to the named patch (new files included).
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd); cd "$root"
name=${1:-0003-win64-host.patch}
base=$(mktemp -d); trap 'rm -rf "$base"' EXIT
cp -a external/flatout2-portmaster/runtime external/flatout2-portmaster/third_party "$base/"
for p in tools/recomp/patches/*.patch; do
    [[ $(basename "$p") < $name ]] && patch -s -d "$base" -p1 < "$p"
done
out=tools/recomp/patches/$name
( cd "$root/build/src" && for d in runtime third_party; do diff -ruN --exclude='*.orig' --exclude='*.rej' "$base/$d" "$d" || true; done ) |
    sed -E "s#^--- $base/([^\t]*)\t.*#--- a/\1#; s#^\+\+\+ ([^\t]*)\t.*#+++ b/\1#" | grep -v '^diff ' > "$out.tmp"
mv "$out.tmp" "$out"
touch build/src/.patched   # build/src already holds these edits
echo "$out: $(grep -c '^@@' "$out") hunks in $(grep -c '^+++ ' "$out") files"
