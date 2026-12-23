#!/usr/bin/env bash
# Build the launcher's AppImage.
#
#   tools/release/appimage/build.sh <launcher-binary> <out-dir>
#
# Writes <out-dir>/FlatOut2Recomp-Launcher-x86_64.AppImage and prints its path on the last stdout line. The AppDir is
# AppDir/ next to this script (AppRun, the .desktop file, the icon) plus the binary. appimagetool and the type-2
# runtime come from the pinned URLs in tools/release/launcher_pins.txt and must match the pinned SHA-256 (no fallback:
# a mismatch fails). appimagetool gets the verified runtime explicitly (--runtime-file) and runs with
# --appimage-extract-and-run, so no FUSE is needed. Environment:
#   FO2_APPIMAGE_CACHE  where the two tools are downloaded to and kept (default: <out-dir>/.tools); a file already
#                       there is verified, never replaced
#   FO2_LAUNCHER_PINS   another pins file (tests)
#   SOURCE_DATE_EPOCH   passed through to appimagetool for reproducible timestamps
set -euo pipefail

if [[ $# != 2 ]]; then
    echo "Usage: $0 <launcher-binary> <out-dir>" >&2
    exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
binary=$1
[[ -f $binary && -x $binary && ! -L $binary ]] || { echo "appimage: not an executable file: $binary" >&2; exit 1; }
binary=$(cd -- "$(dirname -- "$binary")" && pwd -P)/$(basename -- "$binary")
mkdir -p -- "$2"
out=$(cd -- "$2" && pwd -P)
pins=${FO2_LAUNCHER_PINS:-$here/../launcher_pins.txt}
cache=${FO2_APPIMAGE_CACHE:-$out/.tools}
mkdir -p -- "$cache"
final=$out/FlatOut2Recomp-Launcher-x86_64.AppImage

fetch() {   # <pin name> -> prints the verified file's path
    local name=$1 line sum url file
    line=$(awk -v n="$name" '$1 == n && $1 !~ /^#/ { print; exit }' "$pins")
    [[ -n $line ]] || { echo "appimage: no pin named $name in $pins" >&2; return 1; }
    read -r _ sum url <<< "$line"
    [[ $sum =~ ^[0-9a-f]{64}$ && $url == https://* ]] || { echo "appimage: malformed pin for $name" >&2; return 1; }
    file=$cache/$name
    if [[ ! -e $file ]]; then
        curl -fsSL --proto '=https' --proto-redir '=https' --retry 3 -A fo2recomp-release -o "$file.part" "$url" >&2 \
            || { echo "appimage: download of $name failed" >&2; rm -f -- "$file.part"; return 1; }
        mv -- "$file.part" "$file"
    fi
    if [[ $(sha256sum -- "$file" | cut -d' ' -f1) != "$sum" ]]; then
        echo "appimage: $name does not match its pinned SHA-256 ($sum): refusing to use it" >&2
        return 1
    fi
    printf '%s\n' "$file"
}
tool=$(fetch appimagetool)
runtime=$(fetch runtime)
chmod +x -- "$tool"

work=$(mktemp -d "${TMPDIR:-/tmp}/fo2-appimage.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
appdir=$work/FlatOut2Recomp-Launcher.AppDir
cp -r -- "$here/AppDir" "$appdir"
mkdir -p -- "$appdir/usr/bin"
install -m 0755 -- "$binary" "$appdir/usr/bin/FlatOut2Recomp-Launcher"
ln -s flatout2recomp-launcher.png "$appdir/.DirIcon"
chmod 0755 -- "$appdir/AppRun"

rm -f -- "$final"
ARCH=x86_64 "$tool" --appimage-extract-and-run --runtime-file "$runtime" --no-appstream "$appdir" "$final" >&2
[[ -s $final ]] || { echo "appimage: appimagetool wrote nothing" >&2; exit 1; }
chmod 0755 -- "$final"
printf '%s\n' "$final"
