// P6 editor CLI: Markdown parsing, document model, conflict check, safe write,
// workflow graph validation, Copy/Reference/Fork operations.
//
// Commands:
//   parse <file>            -> parse markdown and print elements
//   conflict <path> <hash>  -> check external modification
//   safe-write <path>       -> safe write demo
//   graph validate <json>   -> validate workflow graph (minimal)
//   graph copy <node-id>    -> copy node in workflow graph

#include <cstdio>
#include <string>
#include <vector>

#include "loom/editor/conflict_check.h"
#include "loom/editor/document_model.h"
#include "loom/editor/markdown_parser.h"
#include "loom/editor/safe_writer.h"
#include "loom/editor/workflow_graph.h"
#include "loom/editor/workflow_ops.h"

namespace {

bool read_file(const std::string& path, std::string& out) {
  FILE* f = std::fopen(path.c_str(), "r");
  if (!f) return false;
  out.clear();
  char buf[4096];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
    out.append(buf, n);
  }
  std::fclose(f);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
  if (args.empty()) {
    std::fprintf(stderr, "usage: loom-editor <parse|conflict|safe-write|graph> [args]\n");
    return 2;
  }

  if (args[0] == "parse") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: parse <file>\n");
      return 2;
    }
    std::string text;
    if (!read_file(args[1], text)) {
      std::fprintf(stderr, "cannot read %s\n", args[1].c_str());
      return 1;
    }
    loom::editor::MarkdownParser parser;
    loom::editor::ParseResult result;
    if (!parser.parse(text, result)) {
      std::fprintf(stderr, "parse failed\n");
      return 1;
    }
    std::printf("format=%s elements=%zu\n", result.format.c_str(), result.elements.size());
    for (const auto& el : result.elements) {
      std::printf("  %s [%d-%d] %s\n", el.kind.c_str(), el.range.start_line,
                  el.range.end_line, el.text.substr(0, 40).c_str());
    }
    return 0;
  }

  if (args[0] == "conflict") {
    if (args.size() < 4) {
      std::fprintf(stderr, "usage: conflict <path> <hash> <mtime>\n");
      return 2;
    }
    loom::editor::FileProbe baseline;
    baseline.content_hash = "original";
    baseline.mtime = "0";
    const auto result = loom::editor::detect_conflict(baseline, args[1], args[2], args[3]);
    std::printf("conflict=%d reason=%s\n", (int)result.conflict, result.reason.c_str());
    return 0;
  }

  if (args[0] == "safe-write") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: safe-write <path>\n");
      return 2;
    }
    const std::string content = "hello from loom-editor\n";
    const bool ok = loom::editor::safe_write(args[1], content);
    std::printf("safe_write=%d\n", (int)ok);
    return ok ? 0 : 1;
  }

  if (args[0] == "graph") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: graph <validate|copy> [args]\n");
      return 2;
    }
    if (args[1] == "validate") {
      loom::editor::WorkflowGraph graph;
      graph.nodes = {{"n1", "A", {}}, {"n2", "B", {}}};
      graph.connections = {{"c1", "n1", "out", "n2", "in"}};
      std::string error;
      const bool ok = loom::editor::validate_graph(graph, &error);
      std::printf("validate=%d error=%s\n", (int)ok, error.c_str());
      return 0;
    }
    if (args[1] == "copy") {
      if (args.size() < 3) {
        std::fprintf(stderr, "usage: graph copy <node-id>\n");
        return 2;
      }
      loom::editor::WorkflowGraph graph;
      graph.nodes = {{"n1", "A", {}}};
      std::string new_id;
      const auto result = loom::editor::copy_node(graph, args[2], loom::editor::NodeCopyKind::Copy, &new_id);
      std::printf("copy ok=%d new_id=%s nodes=%zu\n", (int)result.ok, new_id.c_str(), graph.nodes.size());
      return result.ok ? 0 : 1;
    }
  }

  std::fprintf(stderr, "unknown command %s\n", args[0].c_str());
  return 2;
}
