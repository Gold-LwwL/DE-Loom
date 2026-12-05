find_package(X11 REQUIRED)

add_library(loom-x11 STATIC
  src/display.cc
  src/window.cc
  src/embedding.cc
  src/wm.cc
)

target_include_directories(loom-x11 PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-x11 PUBLIC X11::X11)
