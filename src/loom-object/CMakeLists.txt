find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)

add_library(loom-object STATIC
  src/object.cc
  src/object_store.cc
  src/scanner.cc
)

target_include_directories(loom-object PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-object PUBLIC
  SQLite::SQLite3
  Threads::Threads
  loom-platform
)
