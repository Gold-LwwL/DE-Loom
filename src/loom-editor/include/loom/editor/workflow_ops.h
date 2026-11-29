#pragma once

#include <string>
#include <vector>

#include "loom/editor/workflow_graph.h"

namespace loom::editor {

// Copy/Reference/Fork semantics (docs/06 §6).
enum class NodeCopyKind : uint8_t { Copy, Reference, Fork };

struct NodeCopyResult {
  bool ok = false;
  std::string new_node_id;
  std::string reason;
};

// Copies a node within the graph:
// - Copy: deep clone (new id, independent ports).
// - Reference: same node id, extra alias port.
// - Fork: split execution path (new node, shared inputs).
NodeCopyResult copy_node(WorkflowGraph& graph,
                         const std::string& node_id,
                         NodeCopyKind kind,
                         std::string* new_node_id = nullptr);

}  // namespace loom::editor