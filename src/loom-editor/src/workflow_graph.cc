#include "loom/editor/workflow_graph.h"

#include <set>
#include <string>
#include <utility>
#include <vector>

namespace loom::editor {

bool validate_graph(const WorkflowGraph& graph, std::string* error) {
  std::set<std::string> node_ids;
  for (const auto& node : graph.nodes) {
    node_ids.insert(node.node_id);
  }
  for (const auto& conn : graph.connections) {
    if (!node_ids.count(conn.source_node) || !node_ids.count(conn.target_node)) {
      if (error) *error = "connection references missing node";
      return false;
    }
    if (conn.source_node == conn.target_node) {
      if (error) *error = "self-loop not allowed";
      return false;
    }
  }
  return true;
}

}  // namespace loom::editor