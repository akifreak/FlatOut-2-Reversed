cmake_minimum_required(VERSION 3.21)
project(FlatOut2Guest LANGUAGES C)

# The platform scripts supply the same ABI flags as their direct compiler
# path. Keep them out of CMAKE_C_FLAGS so compiler probes need no guest headers.
get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
# FO2_BUILD_DIR moves the generated inputs out of the source tree (the release kit's builder, tools/release/fo2build.py).
set(FO2_BUILD_DIR "${root}/build" CACHE PATH "Directory with the local lift: gen/")
set(gen "${FO2_BUILD_DIR}/gen")
set(tools "${root}/tools/recomp")
set(options "${CMAKE_CURRENT_BINARY_DIR}/guest-options.txt")
set(prepare "${tools}/readable_guest.py")
file(STRINGS "${options}" flags ENCODING UTF-8)
file(GLOB sources CONFIGURE_DEPENDS "${gen}/*recomp_*.c")
if(NOT sources)
    message(FATAL_ERROR "No generated sources in ${gen}. Run lift.sh first.")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${options}" "${prepare}" ${sources})
include("${CMAKE_CURRENT_LIST_DIR}/../AdapterRegistry.cmake")
execute_process(COMMAND "${FO2_PYTHON}" -I "${prepare}" "${gen}" "${CMAKE_CURRENT_BINARY_DIR}"
                        ${fo2_adapters_registered}
                COMMAND_ERROR_IS_FATAL ANY)

set(inputs "")
foreach(source IN LISTS sources)
    get_filename_component(name "${source}" NAME)
    set(filtered "${CMAKE_CURRENT_BINARY_DIR}/readable/${name}")
    if(EXISTS "${filtered}")
        list(APPEND inputs "${filtered}")
    else()
        list(APPEND inputs "${source}")
    endif()
endforeach()

add_library(fo2_guest OBJECT ${inputs})
target_compile_options(fo2_guest PRIVATE ${flags})
file(GENERATE OUTPUT guest-objects.txt
     CONTENT "$<JOIN:$<TARGET_OBJECTS:fo2_guest>,\n>\n" NEWLINE_STYLE UNIX)
