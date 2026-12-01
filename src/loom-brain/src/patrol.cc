#include "loom/brain/patrol.h"

#include <chrono>
#include <ctime>

namespace loom::brain {

namespace {
int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

bool is_non_terminal(task::TaskState state) {
  return state == task::TaskState::Running || state == task::TaskState::Queued ||
         state == task::TaskState::Paused || state == task::TaskState::Blocked ||
         state == task::TaskState::NeedsUserInput;
}
}  // namespace

Patrol::Patrol(int stale_threshold_ms, int question_timeout_ms)
    : stale_threshold_ms_(stale_threshold_ms),
      question_timeout_ms_(question_timeout_ms) {}

PatrolResult Patrol::inspect(task::TaskStore& tasks,
                             platform::QuestionStore& questions) {
  PatrolResult result;

  std::vector<task::Task> tasks_all = tasks.load_all();
  result.inspected_tasks = static_cast<int>(tasks_all.size());

  const int64_t now = now_ms();
  for (const auto& task : tasks_all) {
    if (is_non_terminal(task.state) &&
        now - task.updated_at_ms >= stale_threshold_ms_) {
      result.stale_tasks++;
      result.notes.push_back(task.task_id + " stale (" +
                              task::to_string(task.state) + ")");
    }
  }

  std::vector<platform::UserQuestion> pending;
  questions.load_by_status("pending", pending);
  for (const auto& question : pending) {
    const int64_t deadline = question.deadline_ms > 0
                                 ? question.deadline_ms
                                 : question.created_at_ms + question_timeout_ms_;
    if (deadline > 0 && now >= deadline) {
      if (questions.expire_question(question.question_id)) {
        result.expired_questions++;
        result.notes.push_back(question.question_id + " expired");
      }
    }
  }
  return result;
}

}  // namespace loom::brain
