cmake_minimum_required(VERSION 3.20)
project(fo2_launcher LANGUAGES CXX)

# A project of its own: not wired into the root project, its presets, CI or the release kit.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)

add_library(fo2_progress STATIC src/progress.cpp)
target_include_directories(fo2_progress PUBLIC include)
if(MSVC)
  target_compile_options(fo2_progress PRIVATE /W4)
else()
  target_compile_options(fo2_progress PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
  add_executable(progress_test tests/progress_test.cpp)
  target_link_libraries(progress_test PRIVATE fo2_progress)
  add_test(NAME progress_parser COMMAND progress_test)
endif()
