#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace loom::task {

// Task state machine per docs/09.
enum class TaskState {
  Draft,
  Validating,
  Ready,
  Approved,
  Queued,
  Running,
  Completed,
  Failed,
  Timeout,
  Paused,
  Blocked,
  Cancelled,
  NeedsUserInput,
  RecoveryRequired,
};

const char* to_string(TaskState state);
bool from_string(const std::string& text, TaskState& out);

// Returns true if the transition is legal per docs/09 state machine.
bool is_valid_transition(TaskState from, TaskState to);

// Persistent task object per docs/09. Brain creates proposals (Draft/Blocked)
// and never executes business commands itself.
struct TaskCheckpoint {
  std::string task_id;
  std::string checkpoint_id;
  int64_t checkpoint_ms = 0;
  std::string note;
};

struct Task {
  std::string task_id;
  std::string identity;
  std::string description;
  std::string inputs;
  std::string parameters;
  std::string dependencies;
  std::string priority;
  TaskState state = TaskState::Draft;
  int progress = 0;
  std::string execution;
  std::string result;
  std::string recovery_policy;
  int64_t created_at_ms = 0;
  int64_t updated_at_ms = 0;
  // History entries: "time|from|to|reason".
  std::vector<std::string> history;
};

}  // namespace loom::task
