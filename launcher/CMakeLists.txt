cmake_minimum_required(VERSION 3.20)
project(fo2_launcher LANGUAGES CXX)

# A project of its own: not wired into the root project, its presets, CI or the release kit.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(CTest)

function(fo2_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()

add_library(fo2_progress STATIC src/progress.cpp)
target_include_directories(fo2_progress PUBLIC include)
fo2_warnings(fo2_progress)

if(BUILD_TESTING)
  add_executable(progress_test tests/progress_test.cpp)
  target_link_libraries(progress_test PRIVATE fo2_progress)
  add_test(NAME progress_parser COMMAND progress_test)
endif()

# Everything below needs SDL3 (process API, filesystem helpers, window). Without it only the parser is built.
find_package(SDL3 CONFIG QUIET)
if(NOT SDL3_FOUND)
  message(STATUS "launcher: SDL3 not found; only the progress parser and its test are built "
                 "(set SDL3_DIR, or CMAKE_PREFIX_PATH to an SDL3 install)")
  return()
endif()
if(TARGET SDL3::SDL3)
  set(FO2_SDL3_TARGET SDL3::SDL3)
else()
  set(FO2_SDL3_TARGET SDL3::SDL3-shared)
endif()

find_package(Threads REQUIRED)

add_library(fo2_runner STATIC src/runner.cpp src/paths.cpp)
target_include_directories(fo2_runner PUBLIC include)
target_link_libraries(fo2_runner PUBLIC fo2_progress ${FO2_SDL3_TARGET} Threads::Threads)
fo2_warnings(fo2_runner)

# Windows: link the C++ runtime statically, as the game does (cmake/HostLink.cmake), so the launcher is one exe
# next to SDL3.dll. Guarded: the flag is a GNU/clang one.
function(fo2_static_runtime target)
  if(WIN32 AND NOT MSVC)
    target_link_options(${target} PRIVATE -static -static-libgcc -static-libstdc++)
  endif()
endfunction()

if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_executable(runner_test tests/runner_test.cpp)
    target_link_libraries(runner_test PRIVATE fo2_runner)
    target_compile_definitions(runner_test PRIVATE
      "FO2_TEST_PYTHON=\"${Python3_EXECUTABLE}\""
      "FO2_TEST_FAKE=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fake_builder.py\"")
    fo2_warnings(runner_test)
    fo2_static_runtime(runner_test)
    add_test(NAME runner_state_machine COMMAND runner_test)
    set_tests_properties(runner_state_machine PROPERTIES TIMEOUT 120)
  else()
    message(STATUS "launcher: no Python 3 interpreter; the runner test is skipped")
  endif()
endif()

# The window: Dear ImGui (external/imgui, a submodule of the main checkout) with SDL3 platform and renderer backends.
set(FO2_IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../external/imgui" CACHE PATH "Dear ImGui checkout")
if(NOT EXISTS "${FO2_IMGUI_DIR}/backends/imgui_impl_sdlrenderer3.cpp")
  message(STATUS "launcher: Dear ImGui not found in ${FO2_IMGUI_DIR} (git submodule update --init external/imgui); "
                 "the window (fo2_launcher) is not built")
  return()
endif()

add_executable(fo2_launcher WIN32
  src/gui_main.cpp
  ${FO2_IMGUI_DIR}/imgui.cpp
  ${FO2_IMGUI_DIR}/imgui_draw.cpp
  ${FO2_IMGUI_DIR}/imgui_tables.cpp
  ${FO2_IMGUI_DIR}/imgui_widgets.cpp
  ${FO2_IMGUI_DIR}/backends/imgui_impl_sdl3.cpp
  ${FO2_IMGUI_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
target_include_directories(fo2_launcher PRIVATE ${FO2_IMGUI_DIR} ${FO2_IMGUI_DIR}/backends)
target_link_libraries(fo2_launcher PRIVATE fo2_runner)
fo2_warnings(fo2_launcher)
fo2_static_runtime(fo2_launcher)
# imgui's own sources are not ours to warn about
set_source_files_properties(
  ${FO2_IMGUI_DIR}/imgui.cpp ${FO2_IMGUI_DIR}/imgui_draw.cpp ${FO2_IMGUI_DIR}/imgui_tables.cpp
  ${FO2_IMGUI_DIR}/imgui_widgets.cpp ${FO2_IMGUI_DIR}/backends/imgui_impl_sdl3.cpp
  ${FO2_IMGUI_DIR}/backends/imgui_impl_sdlrenderer3.cpp PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>")

# A few frames, offscreen: `--frames N` makes the window exit by itself (SDL_VIDEO_DRIVER=offscreen or dummy needs
# no display; the software renderer is used then).
if(BUILD_TESTING AND Python3_Interpreter_FOUND)
  add_test(NAME launcher_gui_smoke COMMAND fo2_launcher --frames 5 --driver offscreen --dry-run --autostart build
           --builder ${CMAKE_CURRENT_SOURCE_DIR}/tests/fake_builder.py
           --python ${Python3_EXECUTABLE})
  set_tests_properties(launcher_gui_smoke PROPERTIES TIMEOUT 60)
endif()
