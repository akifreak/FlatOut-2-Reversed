# The guest compiler and source selection still live in the host scripts.
# Read their exact list instead of globbing the persistent object cache.
include("${CMAKE_CURRENT_LIST_DIR}/AdapterRegistry.cmake")
set(guest_list "${CMAKE_CURRENT_BINARY_DIR}/guest-objects.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${guest_list}")
file(STRINGS "${guest_list}" guest_objects ENCODING UTF-8)
if(NOT guest_objects)
    message(FATAL_ERROR "No guest objects. Run the host build script first.")
endif()
set_source_files_properties(${guest_objects} PROPERTIES EXTERNAL_OBJECT TRUE)
add_executable(fo2_game $<TARGET_OBJECTS:fo2_readable> $<TARGET_OBJECTS:fo2_adapters>
               ${runtime_objects} ${guest_objects})
set_target_properties(fo2_game PROPERTIES LINKER_LANGUAGE CXX)
foreach(symbol IN LISTS fo2_adapters_registered)
    target_link_options(fo2_game PRIVATE "-Wl,--wrap=${symbol}")
endforeach()

if(WIN32)
    # The guest call cache stores 32-bit addresses. Keep the executable
    # below 4 GiB and match the 64 MiB stacks of runtime-created threads.
    set_target_properties(fo2_game PROPERTIES OUTPUT_NAME FlatOut2 WIN32_EXECUTABLE ON)
    target_link_options(fo2_game PRIVATE -static -Wl,--image-base=0x10000000
        -Wl,--disable-dynamicbase -Wl,--disable-high-entropy-va -Wl,--stack,0x4000000)
    target_link_libraries(fo2_game PRIVATE "${FO2_SDL_DIR}/lib/libSDL3.dll.a" pthread ws2_32
        iphlpapi kernel32 user32 gdi32 winmm imm32 ole32 oleaut32 version uuid advapi32 setupapi shell32)
else()
    set_target_properties(fo2_game PROPERTIES OUTPUT_NAME fo2.x86_64)
    target_link_options(fo2_game PRIVATE -rdynamic -no-pie)
    target_link_libraries(fo2_game PRIVATE PkgConfig::SDL3
        "${build}/dxvk/linux-install/lib/libdxvk_d3d9.so" pthread dl m)
endif()
