cmake_minimum_required(VERSION 3.16)
project(loom VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

enable_testing()

add_subdirectory(src/loom-x11)
add_subdirectory(src/loom-platform)
add_subdirectory(src/loom-desktop)
add_subdirectory(src/loom-graphics)
add_subdirectory(src/loom-task)
add_subdirectory(src/loom-interaction)
add_subdirectory(src/loom-brain)
add_subdirectory(src/loom-object)
add_subdirectory(src/loom-schedule)
add_subdirectory(tools)
add_subdirectory(tests)
