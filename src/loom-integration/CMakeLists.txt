add_library(loom-integration STATIC
  src/remote_security.cc
  src/public_services.cc
  src/freebsd_probe.cc
  src/timeline_compare.cc
  src/application_registry.cc
  src/process_application_adapter.cc
)

target_include_directories(loom-integration PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-integration PUBLIC
  loom-platform
  loom-schedule
)
