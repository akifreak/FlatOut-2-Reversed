# Linux to Windows x64, using the toolchain from tools/recomp/build-win64.sh.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
find_program(FO2_MINGW_CC x86_64-w64-mingw32-clang
    HINTS "$ENV{MINGW}/bin" /opt/llvm-mingw/bin REQUIRED)
set(CMAKE_C_COMPILER "${FO2_MINGW_CC}")
