# Cross toolchain for the Windows launcher: the llvm-mingw root comes from the MINGW environment variable
# (launcher/ci/fetch_llvm_mingw.sh), the compiler the kit uses for SDL3.
if(NOT DEFINED ENV{MINGW})
  message(FATAL_ERROR "MINGW must name the llvm-mingw root")
endif()
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER "$ENV{MINGW}/bin/x86_64-w64-mingw32-clang")
set(CMAKE_CXX_COMPILER "$ENV{MINGW}/bin/x86_64-w64-mingw32-clang++")
set(CMAKE_RC_COMPILER "$ENV{MINGW}/bin/x86_64-w64-mingw32-windres")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
