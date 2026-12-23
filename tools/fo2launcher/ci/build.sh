#!/usr/bin/env bash
# Build the release executable and check its direct shared-library imports.
set -euo pipefail
# Annotations make the cause readable in the run's summary without a token.
trap 'echo "::error title=ci/build.sh::failed at line $LINENO: $BASH_COMMAND"' ERR
# GitHub's Windows runners have LLVM here, but Git Bash does not always have it on PATH.
PATH="$PATH:/c/Program Files/LLVM/bin"

if [[ $# != 2 || ( $1 != linux && $1 != windows ) ]]; then
    echo "Usage: $0 <linux|windows> <out-dir>" >&2
    exit 2
fi

platform=$1
mkdir -p -- "$2"
out=$(cd -- "$2" && pwd -P)
cd -- "$(dirname -- "$0")/.."
active=$(rustup show active-toolchain)
echo "$active" >&2
[[ $active == 1.100.0-* ]] || { echo "Expected Rust 1.100.0" >&2; exit 1; }

name=FlatOut2Recomp-Launcher
if [[ $platform == linux ]]; then
    target=x86_64-unknown-linux-gnu
    filename=$name
else
    target=x86_64-pc-windows-msvc
    filename=$name.exe
    export CARGO_ENCODED_RUSTFLAGS=$'-C\x1ftarget-feature=+crt-static'
fi

build_dir=${CARGO_TARGET_DIR:-target}
cargo build --locked --release --target "$target" --target-dir "$build_dir" --bin "$name" >&2
binary="$build_dir/$target/release/$filename"

if [[ $platform == linux ]]; then
    imports=$(readelf -d -- "$binary" | sed -n 's/.*(NEEDED).*Shared library: \[\(.*\)\]/\1/p')
    allowed='^(lib(c|m|dl|rt|pthread)\.so\.[0-9]+|ld-linux-x86-64\.so\.2|libgcc_s\.so\.1|libstdc\+\+\.so\.6|lib(xkbcommon(-x11)?|xcb|X11|X11-xcb|wayland-client|vulkan|fontconfig)\.so\.(0|1)|libfreetype\.so\.6|lib(ssl|crypto)\.so\.(3|4))$'
else
    imports=$(llvm-objdump -p "$binary" | sed -n 's/^[[:space:]]*DLL Name: \([^[:space:]]*\).*/\1/p' \
        | tr '[:upper:]' '[:lower:]')
    allowed='^(api-ms-win-[a-z0-9-]+|advapi32|bcrypt|bcryptprimitives|icuuc|uiautomationcore|cfgmgr32|combase|comctl32|crypt32|d3d11|d3dcompiler_47|dbghelp|dcomp|dwmapi|dwrite|dxgi|gdi32|imm32|iphlpapi|kernel32|kernelbase|msimg32|ncrypt|netapi32|normaliz|ntdll|ole32|oleacc|oleaut32|powrprof|propsys|psapi|rpcrt4|secur32|setupapi|shcore|shell32|shlwapi|user32|userenv|usp10|version|windowscodecs|winhttp|winmm|ws2_32|wtsapi32)\.dll$'
fi

if [[ -z $imports ]]; then
    echo "No shared-library imports found in $binary; check the inspection tool." >&2
    echo "::error title=imports::no imports found in $binary (is the inspection tool installed?)"
    exit 1
fi
printf 'Direct imports for %s:\n%s\n' "$binary" "$imports" >&2
unexpected=$(grep -Ev "$allowed" <<<"$imports" || true)
if [[ -n $unexpected ]]; then
    printf 'Unexpected direct imports:\n%s\n' "$unexpected" >&2
    echo "::error title=imports::unexpected direct imports: $(tr '\n' ' ' <<<"$unexpected")"
    exit 1
fi

cp -- "$binary" "$out/$filename"
printf '%s\n' "$out/$filename"
