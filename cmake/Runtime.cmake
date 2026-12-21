# The host scripts prepare the patched runtime and third-party libraries.
# Keep the C++ toolchain and external dependencies out of standalone tests.
enable_language(CXX)
# FO2_BUILD_DIR holds src/runtime, include/ and the optional dependency builds; the release kit's builder
# (tools/release/fo2build.py) puts it outside the read-only kit.
set(FO2_BUILD_DIR "${PROJECT_SOURCE_DIR}/build" CACHE PATH "Directory with src/, include/ and the local lift")
set(build "${FO2_BUILD_DIR}")
set(runtime "${build}/src/runtime")
set(sdk "${runtime}/sdk/include")
set(tools "${PROJECT_SOURCE_DIR}/tools/recomp")
set(FO2_KIT_DEPS "" CACHE PATH "Prebuilt dependencies in an extracted release kit")
if(NOT EXISTS "${runtime}/host/main.cpp" OR NOT EXISTS "${build}/include/fo2_exe_profile.h")
    message(FATAL_ERROR "Prepare the local lift and patched runtime with the host build script first")
endif()

set(imgui "${PROJECT_SOURCE_DIR}/external/imgui")
if(NOT EXISTS "${imgui}/imgui.h")
    message(FATAL_ERROR "Run git submodule update --init external/imgui")
endif()
add_library(fo2_runtime OBJECT
    "${imgui}/imgui.cpp"
    "${imgui}/imgui_draw.cpp"
    "${imgui}/imgui_tables.cpp"
    "${imgui}/imgui_widgets.cpp"
    "${imgui}/backends/imgui_impl_dx9.cpp"
    "${runtime}/host/main.cpp"
    "${runtime}/guest/guest_runtime.cpp"
    "${runtime}/guest/d3d9_bridge.cpp"
    "${runtime}/native/as2_native.c"
    "${runtime}/native/fo2_video.c"
    "${tools}/dxvk/dxvk_host.cpp"
    "${tools}/dxvk/perf_overlay.cpp"
    "${tools}/dxvk/texture_pack.cpp")
set_target_properties(fo2_runtime PROPERTIES C_EXTENSIONS ON CXX_STANDARD 17
                      CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_definitions(fo2_runtime PRIVATE IMGUI_DISABLE_WIN32_FUNCTIONS IMGUI_DISABLE_TIME_FUNCTIONS
    RECOMP_TLS=__thread RECOMP_TLS_STRUCT RECOMP_X87_WINDOW RECOMP_STRICT_ICALL
    NFS_PARALLEL_GUEST NFS_FIXED_GUEST_BASE=0x1000000000ULL NFS_R36S NFS_DXVK
    NFS_D3D9_BACKEND NFS_SDL_AUDIO FO2_D3DX_LIFTED)
target_compile_options(fo2_runtime PRIVATE -ffp-contract=off -fno-strict-aliasing)

if(WIN32)
    set(ffmpeg "${build}/ffmpeg/win64")
    if(FO2_KIT_DEPS)
        set(ffmpeg "${FO2_KIT_DEPS}/ffmpeg")
        set(FO2_SDL_DIR "${FO2_KIT_DEPS}/sdl3")
    endif()
    set(compat "${tools}/win64")
    if(NOT EXISTS "${FO2_SDL_DIR}/include/SDL3/SDL.h")
        message(FATAL_ERROR "Set FO2_SDL_DIR to the SDL3 MinGW development directory")
    endif()
    target_compile_options(fo2_runtime PRIVATE -include "${compat}/win64_compat.h")
    target_include_directories(fo2_runtime PRIVATE "${compat}/compat" "${FO2_SDL_DIR}/include")
    # The implementation itself must see the unmodified system headers.
    add_library(fo2_win64_compat OBJECT "${compat}/win64_compat.c")
    set_target_properties(fo2_win64_compat PROPERTIES C_EXTENSIONS ON)
    target_include_directories(fo2_win64_compat PRIVATE "${compat}/compat")
    target_compile_options(fo2_win64_compat PRIVATE -Wall)
    target_sources(fo2_runtime PRIVATE $<TARGET_OBJECTS:fo2_win64_compat>)
else()
    set(ffmpeg "${build}/ffmpeg/linux")
    set(dxvk "${build}/dxvk/linux-install")
    if(FO2_KIT_DEPS)
        set(ffmpeg "${FO2_KIT_DEPS}/ffmpeg")
        set(dxvk "${FO2_KIT_DEPS}/dxvk")
        add_library(fo2_sdl3 SHARED IMPORTED)
        set_target_properties(fo2_sdl3 PROPERTIES
            IMPORTED_LOCATION "${FO2_KIT_DEPS}/sdl3/lib/libSDL3.so"
            INTERFACE_INCLUDE_DIRECTORIES "${FO2_KIT_DEPS}/sdl3/include")
        set(sdl3_link fo2_sdl3)
    else()
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)
        set(sdl3_link PkgConfig::SDL3)
    endif()
    set(dx "${dxvk}/include/dxvk")
    target_link_libraries(fo2_runtime PRIVATE ${sdl3_link})
    target_include_directories(fo2_runtime SYSTEM PRIVATE "${dx}" "${dx}/windows" "${dx}/directx")
    set_source_files_properties("${runtime}/native/fo2_video.c" PROPERTIES
        COMPILE_DEFINITIONS "FO2_FFMPEG_LIBDIR=\"${ffmpeg}/lib\"")
endif()

# The generated profile and project headers take precedence over SDK copies.
target_include_directories(fo2_runtime PRIVATE
    "${build}/include" "${tools}/include" "${sdk}/dxvk"
    "${runtime}/host" "${runtime}/d3d9_gles" "${runtime}/guest" "${runtime}/native"
    "${sdk}/recomp32" "${sdk}/win32hle")
set_source_files_properties("${runtime}/native/fo2_video.c" PROPERTIES
    INCLUDE_DIRECTORIES "${ffmpeg}/include")
target_include_directories(fo2_runtime PRIVATE "${imgui}")
if(FO2_KIT_DEPS)
    target_include_directories(fo2_runtime SYSTEM PRIVATE "${FO2_KIT_DEPS}/vulkan/include")
endif()

set(runtime_objects "$<TARGET_OBJECTS:fo2_runtime>")
if(WIN32)
    list(APPEND runtime_objects "$<TARGET_OBJECTS:fo2_win64_compat>")
endif()
file(GENERATE OUTPUT "runtime-$<CONFIG>.txt"
     CONTENT "$<JOIN:${runtime_objects},\n>\n" NEWLINE_STYLE UNIX)
