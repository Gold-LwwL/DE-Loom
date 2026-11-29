#include "loom/schedule/recipes.h"

#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace loom::schedule {

bool validate_workflow(const Workflow& workflow,
                       const std::vector<std::pair<std::string, std::string>>& edges) {
  // All node ids must exist in the workflow.
  std::set<std::string> nodes;
  for (const auto& node : workflow.nodes) {
    nodes.insert(node.node_id);
  }
  for (const auto& edge : edges) {
    if (nodes.count(edge.first) == 0 || nodes.count(edge.second) == 0) {
      return false;
    }
  }

  // Cycle detection via DFS on the dependency graph.
  std::set<std::string> state;
  std::vector<std::string> stack;
  std::function<bool(const std::string&)> dfs = [&](const std::string& node) -> bool {
    if (state.count(node)) {
      return true;  // cycle detected
    }
    state.insert(node);
    stack.push_back(node);
    for (const auto& edge : edges) {
      const std::string dependency = edge.first;
      const std::string target = edge.second;
      if (dependency == node) {
        if (dfs(target)) {
          return true;
        }
      }
    }
    stack.pop_back();
    state.erase(node);
    return false;
  };

  for (const auto& node : workflow.nodes) {
    if (dfs(node.node_id)) {
      return false;
    }
  }
  return true;
}

}  // namespace loom::schedule