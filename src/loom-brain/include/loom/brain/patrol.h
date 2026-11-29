#pragma once

#include <string>
#include <vector>

#include "loom/platform/question_store.h"
#include "loom/task/task_store.h"

namespace loom::brain {

// Basic periodic patrol (docs/03 §4): inspects tasks and questions for stale
// states with a configurable threshold; reports notes and expires timed-out
// pending questions.
struct PatrolResult {
  int inspected_tasks = 0;
  int stale_tasks = 0;
  int expired_questions = 0;
  std::vector<std::string> notes;
};

class Patrol {
 public:
  explicit Patrol(int stale_threshold_ms = 120000,
                  int question_timeout_ms = 600000);

  PatrolResult inspect(task::TaskStore& tasks, platform::QuestionStore& questions);

 private:
  int stale_threshold_ms_;
  int question_timeout_ms_;
};

}  // namespace loom::brain
