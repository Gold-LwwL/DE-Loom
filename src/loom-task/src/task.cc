#include "loom/task/task.h"

#include <unordered_map>

namespace loom::task {

namespace {

struct EnumMapping {
  TaskState state;
  const char* name;
};

const EnumMapping kMappings[] = {
    {TaskState::Draft, "draft"},
    {TaskState::Validating, "validating"},
    {TaskState::Ready, "ready"},
    {TaskState::Approved, "approved"},
    {TaskState::Queued, "queued"},
    {TaskState::Running, "running"},
    {TaskState::Completed, "completed"},
    {TaskState::Failed, "failed"},
    {TaskState::Timeout, "timeout"},
    {TaskState::Paused, "paused"},
    {TaskState::Blocked, "blocked"},
    {TaskState::Cancelled, "cancelled"},
    {TaskState::NeedsUserInput, "needs_user_input"},
    {TaskState::RecoveryRequired, "recovery_required"},
};

}  // namespace

const char* to_string(TaskState state) {
  for (const auto& mapping : kMappings) {
    if (mapping.state == state) {
      return mapping.name;
    }
  }
  return "unknown";
}

bool from_string(const std::string& text, TaskState& out) {
  for (const auto& mapping : kMappings) {
    if (text == mapping.name) {
      out = mapping.state;
      return true;
    }
  }
  return false;
}

bool is_valid_transition(TaskState from, TaskState to) {
  switch (from) {
    case TaskState::Draft:
      return to == TaskState::Validating || to == TaskState::Cancelled ||
             to == TaskState::Blocked;
    case TaskState::Validating:
      return to == TaskState::Ready || to == TaskState::Failed ||
             to == TaskState::Blocked || to == TaskState::NeedsUserInput ||
             to == TaskState::Cancelled;
    case TaskState::Ready:
      return to == TaskState::Approved || to == TaskState::Blocked ||
             to == TaskState::NeedsUserInput || to == TaskState::Cancelled;
    case TaskState::Approved:
      return to == TaskState::Queued || to == TaskState::Cancelled;
    case TaskState::Queued:
      return to == TaskState::Running || to == TaskState::Blocked ||
             to == TaskState::RecoveryRequired || to == TaskState::Timeout ||
             to == TaskState::Cancelled;
    case TaskState::Running:
      return to == TaskState::Completed || to == TaskState::Failed ||
             to == TaskState::Timeout || to == TaskState::Paused ||
             to == TaskState::NeedsUserInput ||
             to == TaskState::RecoveryRequired || to == TaskState::Cancelled;
    case TaskState::Paused:
      return to == TaskState::Running || to == TaskState::Ready ||
             to == TaskState::Failed || to == TaskState::Timeout ||
             to == TaskState::RecoveryRequired ||
             to == TaskState::Cancelled;
    case TaskState::Blocked:
      return to == TaskState::Ready || to == TaskState::NeedsUserInput ||
             to == TaskState::Timeout || to == TaskState::Cancelled;
    case TaskState::NeedsUserInput:
      return to == TaskState::Ready || to == TaskState::Running ||
             to == TaskState::Timeout || to == TaskState::Cancelled;
    case TaskState::RecoveryRequired:
      return to == TaskState::Ready || to == TaskState::Failed ||
             to == TaskState::Timeout || to == TaskState::Cancelled;
    case TaskState::Failed:
      return to == TaskState::Ready || to == TaskState::Timeout ||
             to == TaskState::Cancelled;
    case TaskState::Timeout:
      return to == TaskState::RecoveryRequired || to == TaskState::Failed ||
             to == TaskState::Cancelled;
    case TaskState::Completed:
    case TaskState::Cancelled:
      return false;
  }
  return false;
}

}  // namespace loom::task
