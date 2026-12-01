// Unit tests for the persistent task store: durable checkpoints for crash
// recovery and compare-and-transition validation (docs/09, docs/12).
#include "loom/task/task.h"
#include "loom/task/task_store.h"

#include <cstdio>
#include <string>
#include <vector>

#include <sys/stat.h>

namespace {

std::string create_task(loom::task::TaskStore& tasks, const std::string& name) {
  loom::task::Task task;
  task.identity = name;
  task.description = name;
  task.state = loom::task::TaskState::Draft;
  return tasks.create_task(task, "test");
}

int test_checkpoints() {
  const char* dir = "/tmp/loom-p7-test";
  ::mkdir(dir, 0755);
  loom::task::TaskStore tasks;
  if (!tasks.open("/tmp/loom-p7-test/tasks.db")) {
    std::fprintf(stderr, "loom-task test: open failed\n");
    return 1;
  }

  const std::string id = create_task(tasks, "cp-task");
  bool ok = id != "" && tasks.transition_task(id, loom::task::TaskState::Draft,
                                                loom::task::TaskState::Validating,
                                                "test", "test");
  std::vector<loom::task::TaskCheckpoint> checkpoints =
      tasks.load_checkpoints(id);
  ok = ok && checkpoints.size() == 1;
  ok = ok && !checkpoints.front().checkpoint_id.empty() &&
       checkpoints.front().note == "transition draft->validating";

  // Appending the same checkpoint id is idempotent (INSERT OR REPLACE).
  loom::task::TaskCheckpoint dup;
  dup.task_id = id;
  dup.checkpoint_id = "cp-" + id + "-dup";
  dup.checkpoint_ms = 123;
  dup.note = "duplicate";
  ok = ok && tasks.append_checkpoint(dup);
  checkpoints = tasks.load_checkpoints(id);
  ok = ok && checkpoints.size() == 2;

  // Unknown task has no checkpoints.
  checkpoints = tasks.load_checkpoints("missing-task");
  ok = ok && checkpoints.empty();
  std::printf("test_checkpoints: unknown-empty %s\n", ok ? "PASS" : "FAIL");
  tasks.close();
  return ok ? 0 : 1;
}

int test_transition_validation() {
  const char* dir = "/tmp/loom-p7-test";
  ::mkdir(dir, 0755);
  loom::task::TaskStore tasks;
  if (!tasks.open("/tmp/loom-p7-test/tasks.db")) {
    std::fprintf(stderr, "loom-task test: open failed\n");
    return 1;
  }

  const std::string id = create_task(tasks, "transition-task");
  bool ok = tasks.transition_task(id, loom::task::TaskState::Draft,
                                   loom::task::TaskState::Validating,
                                   "valid", "test");
  ok = ok && tasks.transition_task(id, loom::task::TaskState::Validating,
                                    loom::task::TaskState::Ready,
                                    "second", "test");
  loom::task::Task task;
  bool loaded = tasks.load_task(id, task);
  ok = ok && loaded && task.state == loom::task::TaskState::Ready;
  ok = ok && task.history.size() >= 2;
  std::printf("test_transition_validation: valid-transition %s\n", ok ? "PASS" : "FAIL");

  // Compare-and-transition: the caller's from must match the persisted state.
  ok = !tasks.transition_task(id, loom::task::TaskState::Validating,
                               loom::task::TaskState::Ready,
                               "wrong-from", "test");
  std::printf("test_transition_validation: state-mismatch %s\n", ok ? "PASS" : "FAIL");

  // Illegal transition from a persisted state is refused.
  ok = !tasks.transition_task(id, loom::task::TaskState::Ready,
                               loom::task::TaskState::Draft,
                               "illegal", "test");
  std::printf("test_transition_validation: illegal-transition %s\n", ok ? "PASS" : "FAIL");
  tasks.close();
  return ok ? 0 : 1;
}

}  // namespace

int main() {
  int rc = 0;
  rc |= test_checkpoints();
  rc |= test_transition_validation();
  return rc;
}
