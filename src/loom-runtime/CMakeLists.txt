find_package(Threads REQUIRED)

add_library(loom-runtime STATIC
  src/runtime.cc
)

target_include_directories(loom-runtime PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

# loom-runtime depends on the platform EventBus (runtime event publication)
# and Threads (recursive mutex / event queue). Domain modules are only touched
# through public interfaces (RunnableModule), not linked directly.
target_link_libraries(loom-runtime PUBLIC
  Threads::Threads
  loom-platform
)
