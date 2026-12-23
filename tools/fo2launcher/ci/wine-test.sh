#!/bin/bash
# Run the core crate's tests as Windows executables under Wine (developer check; needs llvm-mingw and wine).
# The runner tests need a Windows Python: set FO2_TEST_PYTHON to one that works under Wine, for example
#   FO2_TEST_PYTHON='Z:\path\to\build\deps\llvm-mingw-*\python\bin\python.exe' (the one inside llvm-mingw).
# usage: ci/wine-test.sh [cargo test args...]      The gnu target needs libgcc, which llvm-mingw lacks: use gnullvm.
set -e
cd "$(dirname "$0")/.."
rustup target add x86_64-pc-windows-gnullvm >/dev/null
unwind=$(dirname "$(find /opt/llvm-mingw -path '*x86_64-w64-mingw32*' -name libunwind.dll | head -1)")
export CARGO_TARGET_X86_64_PC_WINDOWS_GNULLVM_LINKER=x86_64-w64-mingw32-clang
export CARGO_TARGET_X86_64_PC_WINDOWS_GNULLVM_RUNNER=wine
export WINEPREFIX="${WINEPREFIX:-/tmp/opencode/wine-l}" WINEDEBUG=-all
export WINEPATH="$(winepath -w "$unwind" 2>/dev/null)"
exec cargo test --locked -p fo2launcher-core --target x86_64-pc-windows-gnullvm "$@"
