cmake_minimum_required(VERSION 3.21)
project(FlatOut2Recomp LANGUAGES C)

# The standalone tests need only a C compiler. The optional runtime target
# uses the dependencies prepared by build.sh and build-win64.sh.

option(FO2_WERROR "Treat warnings as errors" ON)
option(FO2_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(FO2_LINK_HOST "Link a local executable using precompiled guest objects" OFF)
option(FO2_BUILD_RUNTIME "Compile the prepared runtime for the host linker" OFF)
option(FO2_BUILD_TESTS "Build the tests" ON)
option(FO2_TEST_LIFT "Compare against the local lift on Linux" OFF)
option(FO2_CALL_COUNTS "Count the calls the game makes into each readable function (Linux, race test)" OFF)
if(FO2_TEST_LIFT AND NOT FO2_BUILD_TESTS)
    message(FATAL_ERROR "FO2_TEST_LIFT requires FO2_BUILD_TESTS")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

# The functions match the game bit for bit: no fused multiply-add, no errno side channel.
set(fo2_flags -ffp-contract=off -fno-math-errno)
set(fo2_warnings -Wall -Wextra -pedantic)
if(FO2_WERROR)
    list(APPEND fo2_warnings -Werror)
endif()
if(FO2_SANITIZE)
    set(fo2_sanitize -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
endif()

file(GLOB fo2_sources CONFIGURE_DEPENDS src/*/*.c)
add_library(fo2_readable STATIC ${fo2_sources})
target_include_directories(fo2_readable PUBLIC src)
target_compile_options(fo2_readable PRIVATE ${fo2_flags} ${fo2_warnings} ${fo2_sanitize})
target_link_options(fo2_readable PUBLIC ${fo2_sanitize})
if(NOT WIN32)
    target_link_libraries(fo2_readable PUBLIC m)
endif()

# The adapters and their callers must agree on the guest CPU layout.
file(GLOB fo2_adapter_sources CONFIGURE_DEPENDS tools/recomp/*_guest.c)
add_library(fo2_adapters OBJECT ${fo2_adapter_sources})
target_link_libraries(fo2_adapters PUBLIC fo2_readable)
target_include_directories(fo2_adapters SYSTEM PUBLIC tools/recomp/include)
target_compile_definitions(fo2_adapters PUBLIC RECOMP_TLS=__thread RECOMP_TLS_STRUCT RECOMP_X87_WINDOW)
if(FO2_CALL_COUNTS)
    include(cmake/CallCounts.cmake)
endif()
target_compile_options(fo2_adapters PRIVATE ${fo2_flags} ${fo2_warnings} ${fo2_sanitize}
                       -fno-strict-aliasing -fwrapv)

# The shell linkers need every object, including unreferenced wrappers.
# Use generator paths so a deleted source cannot leave a stale link input.
file(GENERATE OUTPUT "readable-$<CONFIG>.txt"
     CONTENT "$<JOIN:$<TARGET_OBJECTS:fo2_readable>,\n>\n$<JOIN:$<TARGET_OBJECTS:fo2_adapters>,\n>\n"
     NEWLINE_STYLE UNIX)

if(FO2_BUILD_RUNTIME OR FO2_LINK_HOST)
    include(cmake/Runtime.cmake)
endif()
if(FO2_LINK_HOST)
    include(cmake/HostLink.cmake)
endif()

if(FO2_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests/adapters)
    file(GLOB fo2_tests CONFIGURE_DEPENDS tests/math/test_*.c tests/runtime/test_*.c)
    foreach(test_source IN LISTS fo2_tests)
        get_filename_component(test_name ${test_source} NAME_WE)
        add_executable(${test_name} ${test_source})
        target_link_libraries(${test_name} PRIVATE fo2_readable)
        target_compile_options(${test_name} PRIVATE ${fo2_flags} ${fo2_warnings} ${fo2_sanitize})
        # The tests use assert(): keep it on in every build type.
        target_compile_options(${test_name} PRIVATE -UNDEBUG)
        add_test(NAME ${test_name} COMMAND ${test_name})
    endforeach()

    target_include_directories(test_presentation PRIVATE tools/recomp/dxvk)

    find_package(Python3 COMPONENTS Interpreter)
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME test_launcher COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/runtime/test_launcher.sh)
        add_test(NAME test_build_inputs
                 COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/math/test_build_inputs.sh ${CMAKE_C_COMPILER})
        find_program(FO2_NINJA ninja HINTS "${CMAKE_CURRENT_SOURCE_DIR}/.venv/bin")
        if(FO2_NINJA)
            get_filename_component(ninja_dir "${FO2_NINJA}" DIRECTORY)
            if(WIN32)
                set(host_platform win64)
                get_filename_component(cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
                find_program(FO2_TEST_CXX x86_64-w64-mingw32-clang++ HINTS "${cc_dir}")
            else()
                set(host_platform linux)
                find_program(FO2_TEST_CXX NAMES c++ clang++ g++)
                find_program(FO2_TEST_PKG_CONFIG pkg-config)
            endif()
            add_test(NAME test_cmake_host
                     COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/math/test_cmake_host.sh
                             ${CMAKE_C_COMPILER} ${host_platform})
            set_tests_properties(test_cmake_host PROPERTIES ENVIRONMENT "PATH=${ninja_dir}:$ENV{PATH}")
            if(Python3_FOUND)
                add_test(NAME test_cmake_guest
                         COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/math/test_cmake_guest.sh
                                 ${CMAKE_C_COMPILER} ${host_platform} ${Python3_EXECUTABLE})
                set_tests_properties(test_cmake_guest PROPERTIES ENVIRONMENT "PATH=${ninja_dir}:$ENV{PATH}")
            endif()
            if(FO2_TEST_CXX AND (WIN32 OR FO2_TEST_PKG_CONFIG))
                add_test(NAME test_cmake_runtime
                         COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/math/test_cmake_runtime.sh
                                 ${CMAKE_C_COMPILER} ${host_platform} ${FO2_TEST_CXX})
                set_tests_properties(test_cmake_runtime PROPERTIES ENVIRONMENT "PATH=${ninja_dir}:$ENV{PATH}")
            endif()
        endif()
    endif()

    if(Python3_FOUND)
        add_test(NAME test_prepare_runtime
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_prepare_runtime.py)
        add_test(NAME test_runtime_archive
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runtime_archive.py)
        add_test(NAME test_readable_guest
                 COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/math/test_readable_guest.py)
    endif()
endif()
