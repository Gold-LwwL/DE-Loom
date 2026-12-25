find_package(X11 REQUIRED)
find_package(Threads REQUIRED)

add_library(loom-desktop-core STATIC
  src/desktop.cc
  src/desktop_timeline.cc
  src/bootstrap.cc
  src/session_runtime.cc
  src/config.cc
  src/embedding_policy.cc
  src/input_method.cc
  src/logging.cc
  src/window_manager.cc
  src/application_host.cc
)

target_include_directories(loom-desktop-core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-desktop-core PUBLIC
  X11::X11
  Threads::Threads
  loom-x11
  loom-platform
  loom-graphics
  loom-graphics3d
  loom-object
  loom-task
  loom-interaction
  loom-manual
  loom-brain-core
  loom-schedule
  loom-runtime
  loom-integration
)
