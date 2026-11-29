// Unit tests for P6 Editor and Composition: Markdown parsing, document model,
// external modification detection, safe writer, workflow graph validation,
// Copy/Reference/Fork semantics.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <sys/stat.h>

#include "loom/editor/conflict_check.h"
#include "loom/editor/document_model.h"
#include "loom/editor/markdown_parser.h"
#include "loom/editor/safe_writer.h"
#include "loom/editor/workflow_graph.h"
#include "loom/editor/workflow_ops.h"

namespace {

bool test_markdown_parser() {
  loom::editor::MarkdownParser parser;
  loom::editor::ParseResult result;
  const std::string text =
      "# Title\n"
      "\n"
      "paragraph line1\n"
      "paragraph line2\n"
      "\n"
      "- list item 1\n"
      "- list item 2\n"
      "\n"
      "```\ncode line1\ncode line2\n```\n";
  if (!parser.parse(text, result)) {
    return false;
  }
  bool heading = false, paragraph = false, list = false, code = false;
  for (const auto& el : result.elements) {
    if (el.kind == "heading") heading = true;
    if (el.kind == "paragraph") paragraph = true;
    if (el.kind == "list") list = true;
    if (el.kind == "code") code = true;
  }
  const bool ok = heading && paragraph && list && code;
  std::printf("test_markdown_parser: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

bool test_document_model() {
  loom::editor::DocumentModel model;
  const std::string text = "# Hello\n\nworld\n";
  if (!model.load("markdown", text)) {
    return false;
  }
  if (model.parse_result().elements.empty()) {
    return false;
  }
  if (!model.set_element_text(0, "# Updated")) {
    return false;
  }
  const bool ok = model.text().find("# Updated") != std::string::npos;
  std::printf("test_document_model: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

bool test_conflict_check() {
  loom::editor::FileProbe baseline;
  baseline.mtime = "100";
  baseline.content_hash = "abc";
  const auto conflict = loom::editor::detect_conflict(
      baseline, "/tmp/loom-p6-test.txt", "def", "200");
  const bool ok = conflict.conflict &&
                  (conflict.reason == "file mtime changed" ||
                   conflict.reason == "content hash changed");
  std::printf("test_conflict_check: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

bool test_safe_writer() {
  const std::string path = "/tmp/loom-p6-test-write.txt";
  const std::string content = "safe content";
  loom::editor::safe_write(path, content);
  FILE* f = std::fopen(path.c_str(), "r");
  if (!f) {
    return false;
  }
  char buf[128] = {};
  std::fread(buf, 1, sizeof(buf) - 1, f);
  std::fclose(f);
  const bool ok = std::strstr(buf, content.c_str()) != nullptr;
  std::printf("test_safe_writer: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

bool test_workflow_graph() {
  loom::editor::WorkflowGraph graph;
  graph.nodes = {{"n1", "A", {}}, {"n2", "B", {}}};
  graph.connections = {{"c1", "n1", "out", "n2", "in"}};
  std::string error;
  bool ok = loom::editor::validate_graph(graph, &error);
  graph.connections.push_back({"c2", "n1", "out", "n1", "in"});
  ok = ok && !loom::editor::validate_graph(graph, &error);
  std::printf("test_workflow_graph: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

bool test_workflow_ops() {
  loom::editor::WorkflowGraph graph;
  graph.nodes = {{"n1", "A", {}}};
  std::string new_id;
  auto copy = loom::editor::copy_node(graph, "n1", loom::editor::NodeCopyKind::Copy, &new_id);
  bool ok = copy.ok && !new_id.empty() && graph.nodes.size() == 2;
  std::printf("test_workflow_ops: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

}  // namespace

int main() {
  int rc = 0;
  if (!test_markdown_parser()) rc = 1;
  if (!test_document_model()) rc = 1;
  if (!test_conflict_check()) rc = 1;
  if (!test_safe_writer()) rc = 1;
  if (!test_workflow_graph()) rc = 1;
  if (!test_workflow_ops()) rc = 1;
  return rc;
}