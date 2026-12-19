#include "loom/desktop/session_runtime.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

class TestWorker final : public loom::schedule::Worker {
 public:
  std::string name() const override { return "test"; }

  loom::schedule::WorkerResult execute(
      loom::schedule::WorkerContext& context) override {
    if (context.report_progress) context.report_progress(50);
    if (context.checkpoint) context.checkpoint("half");
    if (context.cancelled.load()) {
      return {false, "", "cancelled", false};
    }
    return {true, "ok", "", false};
  }
};

bool has_event(const std::vector<loom::platform::EventEnvelope>& events,
               const std::string& type, const std::string& correlation) {
  for (const auto& event : events) {
    if (event.event_type == type &&
        (correlation.empty() || event.correlation_id == correlation)) {
      return true;
    }
  }
  return false;
}

}  // namespace

int main() {
  const std::string dir = "/tmp/loom-session-runtime-test";
  std::filesystem::remove_all(dir);

  {
    loom::desktop::SessionRuntime session;
    std::string error;
    assert(session.start(dir, &error));
    assert(session.started());
    assert(session.brain() != nullptr);
    assert(session.scheduler() != nullptr);
    assert(session.events() != nullptr);
    assert(session.tasks() != nullptr);
    assert(session.health().ok);
    assert(session.health().state == "healthy");
    assert(session.model_status() == "disabled");

    const auto proposal = session.brain()->submit_request(
        "open task t1", "corr-test", "caus-test");
    assert(proposal.status == "proposed");
    assert(!proposal.task_id.empty());

    loom::task::Task task;
    assert(session.tasks()->load_task(proposal.task_id, task));
    assert(task.state == loom::task::TaskState::Draft);

    std::vector<loom::platform::EventEnvelope> events;
    session.events()->load_events(50, events);
    assert(has_event(events, "brain.request.received", "corr-test"));
    assert(has_event(events, "brain.task.proposed", "corr-test"));
    assert(has_event(events, "task.created", "corr-test"));

    const std::string correlation = "corr-approve";
    assert(session.tasks()->transition_task(
        proposal.task_id, loom::task::TaskState::Draft,
        loom::task::TaskState::Validating, "test", "test",
        "task-approve-1", correlation, ""));
    assert(session.tasks()->transition_task(
        proposal.task_id, loom::task::TaskState::Validating,
        loom::task::TaskState::Ready, "test", "test",
        "task-approve-2", correlation, ""));
    assert(session.tasks()->transition_task(
        proposal.task_id, loom::task::TaskState::Ready,
        loom::task::TaskState::Approved, "test", "test",
        "task-approve-3", correlation, ""));

    loom::schedule::ExecutionRequest request;
    request.task_id = proposal.task_id;
    request.worker_name = "test";
    request.correlation_id = "corr-run";
    assert(session.scheduler()->submit(
        request, std::make_unique<TestWorker>()));
    const auto report = session.scheduler()->run_until_idle();
    assert(report.completed == 1);

    assert(session.tasks()->load_task(proposal.task_id, task));
    assert(task.state == loom::task::TaskState::Completed);

    events.clear();
    session.events()->load_events(100, events);
    assert(has_event(events, "scheduler.completed", "corr-run"));
    assert(has_event(events, "worker.completed", "corr-run"));
    assert(has_event(events, "task.transition", correlation));
  }

  {
    loom::desktop::SessionRuntime restarted;
    std::string error;
    assert(restarted.start(dir, &error));
    std::vector<loom::task::Task> tasks = restarted.tasks()->load_all();
    assert(tasks.size() == 1);
    assert(tasks.front().state == loom::task::TaskState::Completed);
    std::vector<loom::platform::EventEnvelope> events;
    restarted.events()->load_events(100, events);
    assert(has_event(events, "brain.request.received", "corr-test"));
    assert(has_event(events, "scheduler.completed", "corr-run"));
  }

  {
    const std::string bad_dir = "/tmp/loom-session-runtime-bad";
    std::filesystem::remove_all(bad_dir);
    std::filesystem::create_directories(bad_dir);
    std::ofstream(bad_dir + "/loom-events.db") << "not a database";
    loom::desktop::SessionRuntime session;
    std::string error;
    assert(!session.start(bad_dir, &error));
    assert(!session.started());
  }

  std::printf("session_runtime_test OK\n");
  return 0;
}
