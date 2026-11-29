add_library(loom-editor STATIC
  src/markdown_parser.cc
  src/document_model.cc
  src/conflict_check.cc
  src/safe_writer.cc
  src/workflow_graph.cc
  src/workflow_ops.cc
)

target_include_directories(loom-editor PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(loom-editor PUBLIC
  loom-object
  loom-platform
)
