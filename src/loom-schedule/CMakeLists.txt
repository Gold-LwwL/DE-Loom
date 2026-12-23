find_package(Threads REQUIRED)

add_library(loom-schedule STATIC
  src/recipes.cc
  src/gpu_manager.cc
  src/scheduler.cc
  src/worker_registry.cc
  src/builtin_workers.cc
  src/timeline.cc
  src/worker_pool.cc
)

target_include_directories(loom-schedule PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-schedule PUBLIC
  Threads::Threads
  loom-task
  loom-platform
)
