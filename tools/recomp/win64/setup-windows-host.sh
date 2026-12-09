#!/usr/bin/env bash
# Fetch the toolchain for building the Windows exe on Windows itself (Git Bash), into build/deps:
# llvm-mingw 20260826 (LLVM 23.1.0, UCRT: the version the Linux cross builds used), glslang 16.7.0 (DXVK's
# shaders), meson and ninja in a venv (pyvenv). Needs Python 3 for Windows (python on PATH).
# FFmpeg's configure/make is not covered: build/ffmpeg/win64 from a Linux build is reused.
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd)
deps=$root/build/deps
mkdir -p "$deps"; cd "$deps"
fetch() {   # <url> <dir it unpacks to> <zip> [<extract into>]
    [[ -d $2 ]] && return
    [[ -f $3 ]] || curl -sSLf -o "$3" "$1"
    python -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$3" "${4:-.}"
}
fetch https://github.com/mstorsjo/llvm-mingw/releases/download/20260826/llvm-mingw-20260826-ucrt-x86_64.zip \
    llvm-mingw-20260826-ucrt-x86_64 llvm-mingw-20260826-ucrt-x86_64.zip
fetch https://github.com/KhronosGroup/glslang/releases/download/16.7.0/glslang-16.7.0-windows-x86_64-release.zip \
    glslang-16.7.0 glslang-16.7.0-windows-x86_64-release.zip glslang-16.7.0
[[ -x pyvenv/Scripts/meson.exe ]] || { python -m venv pyvenv && pyvenv/Scripts/python -m pip install --quiet meson ninja; }
echo "toolchain in $deps"
