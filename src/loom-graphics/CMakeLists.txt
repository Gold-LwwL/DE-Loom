find_package(X11 REQUIRED)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)

pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
pkg_check_modules(PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)
pkg_check_modules(RSVG REQUIRED IMPORTED_TARGET librsvg-2.0)
pkg_check_modules(XRANDR REQUIRED IMPORTED_TARGET xrandr)

# rsvg.h lives in the librsvg-2.0 subdir in Debian/RPM layouts.
find_path(RSVG_HEADER rsvg.h
  PATHS /usr/include/librsvg-2.0/librsvg
  /usr/include/x86_64-linux-gnu/librsvg-2.0/librsvg
  NO_DEFAULT_PATH)
if(NOT RSVG_HEADER)
  message(FATAL_ERROR "rsvg.h not found for SVG icon support")
endif()

add_library(loom-graphics STATIC
  src/layout.cc
  src/renderer.cc
  src/frame_stats.cc
  src/svg_icon.cc
  src/roles.cc
  src/monitors.cc
)

target_include_directories(loom-graphics PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_include_directories(loom-graphics PRIVATE ${RSVG_HEADER})

target_link_libraries(loom-graphics PUBLIC
  X11::X11
  Threads::Threads
  PkgConfig::CAIRO
  PkgConfig::PANGOCAIRO
  PkgConfig::RSVG
  PkgConfig::XRANDR
  loom-x11
)