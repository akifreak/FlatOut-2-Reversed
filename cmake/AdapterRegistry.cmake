# Use the same registration list as the two host linkers. Reconfigure on
# edits even when no adapter source file has changed.
get_filename_component(registry "${CMAKE_CURRENT_LIST_DIR}/../tools/recomp/readable_targets.sh" ABSOLUTE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${registry}")
file(READ "${registry}" contents)
string(REGEX MATCHALL "sub_[0-9A-F]+" fo2_adapters_registered "${contents}")
if(NOT fo2_adapters_registered)
    message(FATAL_ERROR "No adapters registered in ${registry}")
endif()

set(seen "")
foreach(symbol IN LISTS fo2_adapters_registered)
    string(LENGTH "${symbol}" length)
    if(NOT length EQUAL 12 OR symbol IN_LIST seen)
        message(FATAL_ERROR "Invalid or duplicate adapter in ${registry}: ${symbol}")
    endif()
    list(APPEND seen "${symbol}")
endforeach()
