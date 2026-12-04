find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)

add_library(loom-task STATIC
  src/task.cc
  src/task_store.cc
)

target_include_directories(loom-task PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-task PUBLIC
  SQLite::SQLite3
  Threads::Threads
  loom-platform
)
