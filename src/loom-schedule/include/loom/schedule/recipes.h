#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace loom::schedule {

// Recipe / Workflow / Execution separation (docs/09 §3): definitions are
// shared definitions; Execution is a run instance bound to immutable
// definition versions.

// Recipe: reusable script for a class of work.
struct Recipe {
  std::string id;
  std::string name;
  uint32_t version = 1;
  std::string workflow_id;  // or "manual" for single-step recipes
  // Steps (task ids) for a linear recipe, or node ids for workflow recipes.
  std::vector<std::string> steps;
};

// Workflow node: a step bound to a task.
struct WorkflowNode {
  std::string node_id;
  std::string task_id;
};

// Workflow: dependency graph of a run.
struct Workflow {
  std::string id;
  std::vector<WorkflowNode> nodes;
};

// Execution: a real run instance bound to immutable recipe/workflow versions.
struct Execution {
  std::string execution_id;
  std::string task_id;
  std::string recipe_id;
  uint32_t recipe_version = 1;
  std::string workflow_id;
};

// Validates a workflow dependency DAG. `edges` are (dependency, node) pairs;
// every referenced node must exist in the workflow and the graph must be
// acyclic. Returns false on error.
bool validate_workflow(
    const Workflow& workflow,
    const std::vector<std::pair<std::string, std::string>>& edges);

// Checkpoints (docs/09 §5): checkpoint records appended during a run.
struct Checkpoint {
  std::string id;
  int64_t checkpoint_ms = 0;
  std::string note;
};

}  // namespace loom::schedule
