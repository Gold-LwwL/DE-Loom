find_package(SQLite3 REQUIRED)
find_package(CURL REQUIRED)
find_package(Threads REQUIRED)

add_library(loom-platform STATIC
  src/event_bus.cc
  src/schema_migration.cc
  src/event_store.cc
  src/question_store.cc
  src/model_gateway.cc
)

target_include_directories(loom-platform PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-platform PUBLIC
  SQLite::SQLite3
  CURL::libcurl
  Threads::Threads
)
