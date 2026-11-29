#include "loom/editor/workflow_ops.h"

#include <algorithm>
#include <string>
#include <vector>

#include "loom/editor/workflow_graph.h"

namespace loom::editor {

NodeCopyResult copy_node(WorkflowGraph& graph,
                         const std::string& node_id,
                         NodeCopyKind kind,
                         std::string* new_node_id) {
  NodeCopyResult result;
  auto it = std::find_if(graph.nodes.begin(), graph.nodes.end(),
                         [&node_id](const Node& node) { return node.node_id == node_id; });
  if (it == graph.nodes.end()) {
    result.reason = "node not found";
    return result;
  }
  if (kind == NodeCopyKind::Reference) {
    result.ok = true;
    result.reason = "reference alias";
    if (new_node_id) *new_node_id = node_id;
    return result;
  }
  Node copy = *it;
  copy.node_id = node_id + "-copy";
  if (new_node_id) *new_node_id = copy.node_id;
  graph.nodes.push_back(std::move(copy));
  result.ok = true;
  result.new_node_id = graph.nodes.back().node_id;
  return result;
}

}  // namespace loom::editor