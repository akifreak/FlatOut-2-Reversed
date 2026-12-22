#!/usr/bin/env bash
# Prepare the dependency input to make_kit.py. All builds run in a private
# scratch checkout containing only the inputs needed by the dependency scripts.
set -Eeuo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
platform=${1:?platform}
case "$platform" in
    linux-x64) target=linux; cmake_platform=linux-x86_64; ninja_platform=linux ;;
    win-x64) target=win64; cmake_platform=windows-x86_64; ninja_platform=win ;;
    *) echo "Unknown kit platform: $platform" >&2; exit 2 ;;
esac
mkdir -p "${2:?stage directory}" "${3:?release assets directory}"
stage=$(realpath "$2")
assets=$(realpath "$3")
scratch_parent=${RUNNER_TEMP:-$stage}
dejavu_notice=/usr/share/doc/fonts-dejavu-core/copyright

check_prerequisites() {
    local missing=() tool input directory free rust_lib
    local commands=(clang clang++ cmake ninja meson pkg-config curl tar gzip xz unzip make patch
                    sha256sum python3 cargo rustc)
    if [[ $target == win64 ]]; then
        commands+=(x86_64-w64-mingw32-gcc x86_64-w64-mingw32-windres)
        if ! python3 -m pip --version >/dev/null 2>&1; then
            missing+=("Python pip (python3 -m pip)")
        fi
        if ! rust_lib=$(rustc --target x86_64-pc-windows-gnu --print target-libdir 2>/dev/null) ||
                ! compgen -G "$rust_lib/libstd-*.rlib" >/dev/null; then
            missing+=("Rust target x86_64-pc-windows-gnu (rustup target add x86_64-pc-windows-gnu)")
        fi
    fi
    for tool in "${commands[@]}"; do
        command -v "$tool" >/dev/null || missing+=("command: $tool")
    done
    if [[ ! -r $dejavu_notice || ! -s $dejavu_notice ]]; then
        missing+=("DejaVu copyright notice: $dejavu_notice (fonts-dejavu-core)")
    fi
    local inputs=(
        flatout2-portmaster/LICENSE pcrecomp/tools/lift/lift32.py imgui/imgui.h dxvk/meson.build
        dxvk/include/native/directx/d3d9.h dxvk/include/vulkan/include/vulkan/vulkan.h
        dxvk/include/spirv/include/spirv/unified1/spirv.hpp
        dxvk/subprojects/libdisplay-info/meson.build dxvk/subprojects/dxbc-spirv/meson.build
        dxvk/subprojects/dxbc-spirv/submodules/spirv_headers/include/spirv/unified1/spirv.hpp
    )
    for input in "${inputs[@]}"; do
        [[ -f $root/external/$input ]] || missing+=("submodule input: external/$input")
    done
    for directory in "$scratch_parent" "$stage" "$assets"; do
        if ! free=$(df -Pm -- "$directory" | awk 'END {print $4}') || [[ ! $free =~ ^[0-9]+$ ]]; then
            missing+=("cannot check free disk space at $directory")
        elif (( free < 8192 )); then
            missing+=("free disk space at $directory: ${free} MiB available; need at least 8192 MiB")
        fi
    done
    if (( ${#missing[@]} )); then
        printf 'Missing %s kit prerequisites:\n' "$platform" >&2
        printf '  - %s\n' "${missing[@]}" >&2
        exit 1
    fi
}

check_prerequisites
printf '%s kit prerequisites OK\n' "$platform"
trap 'printf "Dependency staging failed (line %s): %s\n" "$LINENO" "$BASH_COMMAND" >&2' ERR

payload=$stage/payload
notices=$stage/notices
scratch=$(mktemp -d "$scratch_parent/fo2-deps.XXXXXXXX")
trap 'rm -rf -- "$scratch"' EXIT
mkdir -p "$payload" "$notices" "$scratch/tools/recomp/win64"
cp "$dejavu_notice" "$notices/DejaVu.txt"
cp "$root"/tools/recomp/{build-dxvk.sh,build-ffmpeg.sh} "$scratch/tools/recomp/"
cp "$root"/tools/recomp/win64/{windows-host.sh,llvm-mingw-x64.txt} "$scratch/tools/recomp/win64/"
mkdir -p "$scratch/tools/recomp/dxvk-patches" "$scratch/external"
cp "$root"/tools/recomp/dxvk-patches/*.patch "$scratch/tools/recomp/dxvk-patches/"
ln -s "$root/external/dxvk" "$scratch/external/dxvk"

fetch() {
    curl --fail --silent --show-error --location --retry 3 "$1" -o "$scratch/$2"
}

# Copy the leaf files selected by the stage rather than the entire installation.
put() {
    local source=$1 destination=$2
    install -D -m "$(stat -Lc '%a' "$source")" "$source" "$payload/$destination"
}

cmake_and_ninja() {
    local cmake_version=3.31.10 ninja_version=1.12.1 extension=tar.gz executable=
    local name="cmake-$cmake_version-$cmake_platform"
    if [[ $target == win64 ]]; then extension=zip; executable=.exe; fi
    fetch "https://github.com/Kitware/CMake/releases/download/v$cmake_version/$name.$extension" "$name.$extension"
    if [[ $target == win64 ]]; then unzip -q "$scratch/$name.zip" -d "$scratch"
    else tar -xf "$scratch/$name.tar.gz" -C "$scratch"; fi
    put "$scratch/$name/bin/cmake$executable" "tools/cmake/bin/cmake$executable"
    mkdir -p "$payload/tools/cmake/share"
    cp -a "$scratch/$name/share/cmake-3.31" "$payload/tools/cmake/share/"
    cp "$scratch/$name/doc/cmake/Copyright.txt" "$notices/CMake.txt"

    fetch "https://github.com/ninja-build/ninja/releases/download/v$ninja_version/ninja-$ninja_platform.zip" ninja.zip
    unzip -q "$scratch/ninja.zip" -d "$scratch/ninja"
    put "$scratch/ninja/ninja$executable" "tools/ninja/ninja$executable"
    fetch "https://raw.githubusercontent.com/ninja-build/ninja/v$ninja_version/COPYING" Ninja.txt
    cp "$scratch/Ninja.txt" "$notices/Ninja.txt"
}

windows_tools() {
    local version=20260826 mingw="llvm-mingw-20260826-ucrt" python=3.12.10
    local release="https://github.com/mstorsjo/llvm-mingw/releases/download/$version"
    fetch "$release/$mingw-ubuntu-22.04-x86_64.tar.xz" mingw-linux.tar.xz
    tar -xf "$scratch/mingw-linux.tar.xz" -C "$scratch"
    export MINGW="$scratch/$mingw-ubuntu-22.04-x86_64"
    fetch "$release/$mingw-x86_64.zip" mingw-win.zip
    unzip -q "$scratch/mingw-win.zip" -d "$scratch"
    local native="$scratch/$mingw-x86_64"
    local destination="$payload/tools/llvm-mingw"
    mkdir -p "$destination"
    for tree in bin include lib share x86_64-w64-mingw32 generic-w64-mingw32; do
        if [[ -d $native/$tree ]]; then cp -aL "$native/$tree" "$destination/"; fi
    done
    # Keep the distribution's component notices even when they are outside
    # its compiler directories.
    while IFS= read -r -d '' file; do
        printf '\n===== %s =====\n\n' "${file#"$native/"}"
        cat "$file"
    done < <(find "$native" -type f \( -iname 'license*' -o -iname 'copying*' \
        -o -iname '*notice*' -o -iname 'copyright*' \) -print0 | sort -z) > "$notices/llvm-mingw.txt"
    test -s "$notices/llvm-mingw.txt"

    fetch "https://www.python.org/ftp/python/$python/python-$python-embed-amd64.zip" python.zip
    unzip -q "$scratch/python.zip" -d "$scratch/python"
    cp "$scratch/python/LICENSE.txt" "$notices/Python.txt"
    for file in "$scratch"/python/{*.dll,*.pyd,python.exe,python3*.zip,python3*._pth}; do
        put "$file" "tools/python/${file##*/}"
    done
    python3 -m pip download --only-binary=:all: --platform win_amd64 --python-version 3.12 \
        --no-deps --dest "$scratch/wheels" capstone==5.0.6 pefile==2024.8.26
    for file in "$scratch"/wheels/*.whl; do unzip -q "$file" -d "$scratch/wheel-files"; done
    for file in "$scratch"/wheel-files/capstone/*.py; do put "$file" "tools/python/capstone/${file##*/}"; done
    put "$scratch/wheel-files/capstone/lib/capstone.dll" tools/python/capstone/lib/capstone.dll
    for file in pefile.py peutils.py; do put "$scratch/wheel-files/$file" "tools/python/$file"; done
    for file in "$scratch"/wheel-files/ordlookup/*.py; do put "$file" "tools/python/ordlookup/${file##*/}"; done
    for package in capstone pefile; do
        cat "$scratch"/wheel-files/"$package"-*.dist-info/{LICENSE*,licenses/LICENSE*} \
            2>/dev/null > "$notices/$package.txt" || test -s "$notices/$package.txt"
    done
}

sdl() {
    local pin=$root/tools/release/sdl3.pin version sha256
    version=$(sed -n 's/^SDL3_VERSION=\([0-9][0-9.]*\)[[:space:]]*$/\1/p' "$pin")
    sha256=$(sed -n 's/^SDL3_SHA256=\([0-9a-f]\{64\}\)[[:space:]]*$/\1/p' "$pin")
    if [[ -z $version || -z $sha256 ]]; then
        echo "tools/release/sdl3.pin lacks a valid SDL3_VERSION or SDL3_SHA256" >&2
        return 1
    fi
    local name=SDL3-$version
    local compiler=(-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++)
    if [[ $target == win64 ]]; then
        compiler=(-DCMAKE_SYSTEM_NAME=Windows
                  "-DCMAKE_C_COMPILER=$MINGW/bin/x86_64-w64-mingw32-clang"
                  "-DCMAKE_CXX_COMPILER=$MINGW/bin/x86_64-w64-mingw32-clang++"
                  "-DCMAKE_RC_COMPILER=$MINGW/bin/x86_64-w64-mingw32-windres")
    fi
    fetch "https://github.com/libsdl-org/SDL/releases/download/release-$version/$name.tar.gz" "$name.tar.gz"
    if ! printf '%s  %s\n' "$sha256" "$scratch/$name.tar.gz" | sha256sum --check --status; then
        echo "$name.tar.gz does not match the SHA-256 in tools/release/sdl3.pin; refusing to build it" >&2
        return 1
    fi
    tar -xf "$scratch/$name.tar.gz" -C "$scratch"
    cmake -S "$scratch/$name" -B "$scratch/sdl-obj" -G Ninja "${compiler[@]}" \
        -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=$scratch/sdl" -DCMAKE_INSTALL_LIBDIR=lib \
        -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
    cmake --build "$scratch/sdl-obj"
    cmake --install "$scratch/sdl-obj"
    for file in "$scratch"/sdl/include/SDL3/*.h; do put "$file" "deps/sdl3/include/SDL3/${file##*/}"; done
    if [[ $target == linux ]]; then
        for file in libSDL3.so libSDL3.so.0; do put "$scratch/sdl/lib/$file" "deps/sdl3/lib/$file"; done
    else
        put "$scratch/sdl/lib/libSDL3.dll.a" deps/sdl3/lib/libSDL3.dll.a
        put "$scratch/sdl/bin/SDL3.dll" deps/sdl3/bin/SDL3.dll
    fi
    cp "$scratch/$name/LICENSE.txt" "$notices/SDL3.txt"
}

dxvk() {
    local upstream="$root/external/dxvk"
    local version=16.7.0
    fetch "https://github.com/KhronosGroup/glslang/releases/download/$version/glslang-$version-linux-x86_64-release.tar.gz" glslang.tar.gz
    mkdir "$scratch/glslang"
    tar -xf "$scratch/glslang.tar.gz" -C "$scratch/glslang"
    local shader_compiler
    shader_compiler=$(find "$scratch/glslang" -type f -name glslangValidator -print -quit)
    if [[ -z $shader_compiler ]]; then
        shader_compiler=$(find "$scratch/glslang" -type f -name glslang -print -quit)
    fi
    test -x "$shader_compiler"
    local output="$scratch/build/dxvk"
    if ! PATH="$(dirname "$shader_compiler"):$PATH" PKG_CONFIG_PATH="$scratch/sdl/lib/pkgconfig" \
            bash "$scratch/tools/recomp/build-dxvk.sh" "$target"; then
        tail -n 60 "$output/$target-build.log" "$output/$target/meson-logs/meson-log.txt" 2>/dev/null || :
        return 1
    fi
    if [[ $target == linux ]]; then
        for file in libdxvk_d3d9.so libdxvk_d3d9.so.0; do
            put "$output/linux-install/lib/$file" "deps/dxvk/lib/$file"
        done
        while IFS= read -r -d '' file; do
            put "$file" "deps/dxvk/include/dxvk/${file#"$output/linux-install/include/dxvk/"}"
        done < <(find "$output/linux-install/include/dxvk" -type f \
            \( -name '*.h' -o -name '*.hpp' \) -print0)
    else
        put "$output/win64/src/d3d9/d3d9.dll" deps/dxvk/bin/d3d9.dll
        put "$output/win64/src/dxgi/dxgi.dll" deps/dxvk/bin/dxgi.dll
    fi
    for subtree in vulkan vk_video; do
        for file in "$upstream/include/vulkan/include/$subtree/"*.h; do
            put "$file" "deps/vulkan/include/$subtree/${file##*/}"
        done
    done
    cat "$upstream/include/vulkan/LICENSE.md" "$upstream/include/vulkan/LICENSES/"*.txt \
        > "$notices/Vulkan-Headers.txt"
    for component in include/native/directx include/spirv subprojects/libdisplay-info subprojects/dxbc-spirv \
            subprojects/dxbc-spirv/submodules/spirv_headers; do
        local label=${component##*/}
        while IFS= read -r -d '' file; do
            printf '\n===== %s =====\n\n' "${file#"$upstream/$component/"}"
            cat "$file"
        done < <(find "$upstream/$component" -maxdepth 2 -type f \
            \( -iname 'copying*' -o -iname 'license*' -o -iname 'copyright*' \) \
            -print0 | sort -z) > "$notices/DXVK-$label.txt"
        # Some subprojects license headers individually instead of having a COPYING.
        if [[ ! -s $notices/DXVK-$label.txt ]]; then rm "$notices/DXVK-$label.txt"; fi
    done
}

ffmpeg() {
    local built="$scratch/build/ffmpeg/$target"
    if ! bash "$scratch/tools/recomp/build-ffmpeg.sh" "$target"; then
        tail -n 60 "$built/build.log" "$built/configure.log" "$built/obj/ffbuild/config.log" 2>/dev/null || :
        return 1
    fi
    local source=("$scratch"/build/deps/ffmpeg-dl/ffmpeg-*.tar.xz)
    local source_name=${source[0]##*/}
    local unpacked="$scratch/build/deps/${source_name%.tar.xz}"
    for subtree in libavcodec libavutil; do
        for file in "$built/include/$subtree/"*.h; do put "$file" "deps/ffmpeg/include/$subtree/${file##*/}"; done
    done
    if [[ $target == linux ]]; then
        for file in libavcodec.so.62 libavutil.so.60; do put "$built/lib/$file" "deps/ffmpeg/lib/$file"; done
        cp "${source[0]}" "$assets/"
    else
        for file in avcodec-62.dll avutil-60.dll; do put "$built/bin/$file" "deps/ffmpeg/bin/$file"; done
    fi
    cat "$unpacked/LICENSE.md" "$unpacked/COPYING.LGPLv2.1" > "$notices/FFmpeg.txt"
    {
        printf 'Source tarball: %s\nPlatform: %s\n\n' "$source_name" "$platform"
        if [[ $target == linux ]]; then clang --version; else "$MINGW/bin/clang" --version; fi
        printf '\n===== ffbuild/config.mak =====\n'
        cat "$built/obj/ffbuild/config.mak"
        printf '\n===== config.h =====\n'
        cat "$built/obj/config.h"
    } > "$assets/ffmpeg-$platform-config.txt"
}

bfstool() {
    # Cargo can resolve and build the vendored package in scratch without
    # creating a lockfile or target directory in the project checkout.
    local source="$scratch/bfstool"
    local log="$stage/logs/bfstool.log"
    local built=release/bfstool-cli destination=release/bfstool-cli
    local status
    mkdir -p "$source" "$stage/logs"
    cp "$root"/tools/bfstool/{Cargo.toml,build.rs} "$source/"
    cp -a "$root/tools/bfstool/src" "$source/"
    local args=(--manifest-path "$source/Cargo.toml" --release --bin bfstool-cli)
    if [[ $target == win64 ]]; then
        export CARGO_TARGET_X86_64_PC_WINDOWS_GNU_LINKER=x86_64-w64-mingw32-gcc
        export WINDRES=x86_64-w64-mingw32-windres
        export CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUSTFLAGS="-C link-arg=-static"
        args+=(--target x86_64-pc-windows-gnu)
        built=x86_64-pc-windows-gnu/release/bfstool-cli.exe
        destination=windows/release/bfstool-cli.exe
    fi
    printf 'bfstool (%s):' "$platform"
    printf ' %q' cargo build "${args[@]}"
    printf '\n'
    if CARGO_TERM_COLOR=never cargo build "${args[@]}" > "$log" 2>&1; then
        cat "$log"
    else
        status=$?
        tail -n 60 "$log" >&2
        printf 'bfstool (%s): cargo build failed (exit %s); see %s\n' "$platform" "$status" "$log" >&2
        return "$status"
    fi
    put "$source/target/$built" "tools/bfstool/target/$destination"
    # Record exact resolved crate versions for the licence audit.
    cp "$source/Cargo.lock" "$notices/bfstool-dependency-versions.txt"
}

cmake_and_ninja
if [[ $target == win64 ]]; then windows_tools; fi
sdl
dxvk
ffmpeg
bfstool
