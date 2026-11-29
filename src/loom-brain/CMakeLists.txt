find_package(Threads REQUIRED)

add_library(loom-brain-core STATIC
  src/brain.cc
  src/state_collector.cc
  src/patrol.cc
)

target_include_directories(loom-brain-core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-brain-core PUBLIC
  Threads::Threads
  loom-platform
  loom-task
  loom-interaction
)
