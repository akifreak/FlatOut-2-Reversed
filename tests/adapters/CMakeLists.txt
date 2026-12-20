# Use the same registration list as the two host linkers. Reconfigure on
# edits even when no adapter source file has changed.
set(registry "${PROJECT_SOURCE_DIR}/tools/recomp/readable_targets.sh")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${registry}")
file(READ "${registry}" contents)
string(REGEX MATCHALL "sub_[0-9A-F]+" symbols "${contents}")
if(NOT symbols)
    message(FATAL_ERROR "No adapters registered in ${registry}")
endif()

set(declarations "")
set(seen "")
foreach(symbol IN LISTS symbols)
    string(LENGTH "${symbol}" length)
    if(NOT length EQUAL 12 OR symbol IN_LIST seen)
        message(FATAL_ERROR "Invalid or duplicate adapter in ${registry}: ${symbol}")
    endif()
    list(APPEND seen "${symbol}")
    string(APPEND declarations "ADAPTER(${symbol})\n")
endforeach()
file(CONFIGURE OUTPUT adapters.inc CONTENT "@declarations@" @ONLY)

add_executable(test_adapter_link link.c)
target_include_directories(test_adapter_link PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(test_adapter_link PRIVATE fo2_adapters)
target_compile_options(test_adapter_link PRIVATE ${fo2_warnings} ${fo2_sanitize})
add_test(NAME test_adapter_link COMMAND test_adapter_link)

if(FO2_TEST_LIFT)
    if(CMAKE_CROSSCOMPILING OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "FO2_TEST_LIFT requires a native Linux build")
    endif()
    find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
    set(math_dir "${PROJECT_SOURCE_DIR}/tests/math")
    set(gen "${PROJECT_SOURCE_DIR}/build/gen")
    set(guest "${PROJECT_SOURCE_DIR}/external/flatout2-portmaster/runtime/guest")
    if(NOT EXISTS "${guest}/arm64_guest.h")
        message(FATAL_ERROR "Initialize the external/flatout2-portmaster submodule for FO2_TEST_LIFT")
    endif()
    if(NOT EXISTS "${gen}/nfs_lw.h" OR NOT EXISTS "${PROJECT_SOURCE_DIR}/build/lift/FlatOut2.exe")
        message(FATAL_ERROR "Run tools/recomp/lift.sh before configuring FO2_TEST_LIFT")
    endif()

    file(GLOB units CONFIGURE_DEPENDS "${gen}/recomp_[0-9]*.c")
    file(GLOB cases CONFIGURE_DEPENDS "${math_dir}/compare_*.inc")
    # Make a removed unit invalidate the reference even if every remaining
    # input is older than the generated header.
    file(CONFIGURE OUTPUT lift-inputs.txt CONTENT "@units@\n@cases@\n" @ONLY)
    set(driver "${math_dir}/lift_test.py")
    set(reference "${CMAKE_CURRENT_BINARY_DIR}/lifted.inc")
    add_custom_command(OUTPUT "${reference}"
        COMMAND "${Python3_EXECUTABLE}" -I "${driver}" --extract "${reference}"
        DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/lift-inputs.txt"
                "${driver}" "${math_dir}/check.py" "${math_dir}/compare.c" ${cases} ${units}
        VERBATIM)

    add_executable(test_lift "${math_dir}/compare.c" "${reference}")
    set_target_properties(test_lift PROPERTIES C_EXTENSIONS ON)
    target_link_libraries(test_lift PRIVATE fo2_adapters)
    target_include_directories(test_lift PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${gen}" "${guest}")
    target_compile_options(test_lift PRIVATE ${fo2_flags} ${fo2_sanitize} -fno-strict-aliasing -fwrapv -UNDEBUG)
    add_test(NAME test_lift COMMAND "${Python3_EXECUTABLE}" -I "${driver}" --run "$<TARGET_FILE:test_lift>")
endif()
