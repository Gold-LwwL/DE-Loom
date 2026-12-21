add_library(loom-manual STATIC
  src/manual.cc
)

target_include_directories(loom-manual PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
