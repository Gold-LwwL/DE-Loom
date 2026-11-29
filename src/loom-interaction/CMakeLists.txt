find_package(Threads REQUIRED)

add_library(loom-interaction STATIC
  src/operation.cc
  src/command_parser.cc
  src/shortcuts.cc
)

target_include_directories(loom-interaction PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-interaction PUBLIC
  Threads::Threads
)
