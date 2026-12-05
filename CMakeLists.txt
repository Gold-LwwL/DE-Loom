cmake_minimum_required(VERSION 3.16)
project(loom VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

enable_testing()

# GL/GLX dev libraries (Mesa); headers live in /usr/include/GL. Imported
# targets so loom-graphics3d links the system GL libs without pkg-config.
find_library(GL_LIBRARY NAMES GL REQUIRED)
find_library(GLX_LIBRARY NAMES GLX REQUIRED)
add_library(GL::GL UNKNOWN IMPORTED)
set_target_properties(GL::GL PROPERTIES IMPORTED_LOCATION "${GL_LIBRARY}")
add_library(GL::GLX UNKNOWN IMPORTED)
set_target_properties(GL::GLX PROPERTIES IMPORTED_LOCATION "${GLX_LIBRARY}")
find_package(X11 REQUIRED)
find_package(Threads REQUIRED)

add_subdirectory(src/loom-x11)
add_subdirectory(src/loom-platform)
add_subdirectory(src/loom-runtime)
add_subdirectory(src/loom-desktop)
add_subdirectory(src/loom-graphics)
add_subdirectory(src/loom-graphics3d)
add_subdirectory(src/loom-task)
add_subdirectory(src/loom-interaction)
add_subdirectory(src/loom-brain)
add_subdirectory(src/loom-object)
add_subdirectory(src/loom-schedule)
add_subdirectory(src/loom-editor)
add_subdirectory(src/loom-integration)
add_subdirectory(tools)
add_subdirectory(tests)
