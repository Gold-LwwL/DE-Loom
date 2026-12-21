// Unit tests for the P5 temporal/task/scheduler foundation: workflow
// validation, parallel + dependency scheduling with CPU budget, state
// persistence, restart recovery, timeline views, GPU capability probe.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>

#include "loom/platform/event_store.h"
#include "loom/schedule/gpu_manager.h"
#include "loom/schedule/recipes.h"
#include "loom/schedule/scheduler.h"
#include "loom/schedule/timeline.h"
#include "loom/schedule/worker.h"
#include "loom/task/task_store.h"

namespace {

bool test_workflow_validation() {
  loom::schedule::Workflow w;
  w.id = "w1";
  w.nodes = {{"n1", "t1"}, {"n2", "t2"}, {"n3", "t3"}};
  bool ok = loom::schedule::validate_workflow(w, {{"n1", "n2"}, {"n2", "n3"}});
  // Cycle n1 -> n2 -> n3 -> n1 must be rejected.
  ok = ok && !loom::schedule::validate_workflow(
                  w, {{"n1", "n2"}, {"n2", "n3"}, {"n3", "n1"}});
  // Missing node reference must be rejected.
  ok = ok && !loom::schedule::validate_workflow(w, {{"ghost", "n1"}});
  std::printf("test_workflow_validation: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}
class LambdaWorker : public loom::schedule::Worker {
 public:
  LambdaWorker(std::string name,
               std::function<loom::schedule::WorkerResult(
                   loom::schedule::WorkerContext&)> fn)
      : name_(std::move(name)), fn_(std::move(fn)) {}
  std::string name() const override { return name_; }
  loom::schedule::WorkerResult execute(
      loom::schedule::WorkerContext& ctx) override {
    return fn_(ctx);
  }

 private:
  std::string name_;
  std::function<loom::schedule::WorkerResult(loom::schedule::WorkerContext&)> fn_;
};

struct Fixture {
  loom::platform::EventStore events;
  loom::task::TaskStore tasks;
  Fixture() {
    std::error_code ec;
    std::filesystem::remove_all("/tmp/loom-p5", ec);
    ::mkdir("/tmp/loom-p5", 0755);
    events.open("/tmp/loom-p5/events.db");
    tasks.open("/tmp/loom-p5/tasks.db");
  }
};

std::string create_task(loom::task::TaskStore& tasks, const std::string& name) {
  loom::task::Task task;
  task.identity = name;
  task.description = name;
  task.state = loom::task::TaskState::Draft;
  return tasks.create_task(task, "test");
}

void approve_task(loom::task::TaskStore& tasks, const std::string& id) {
  tasks.transition_task(id, loom::task::TaskState::Draft,
                        loom::task::TaskState::Validating, "test", "test");
  tasks.transition_task(id, loom::task::TaskState::Validating,
                        loom::task::TaskState::Ready, "test", "test");
  tasks.transition_task(id, loom::task::TaskState::Ready,
                        loom::task::TaskState::Approved, "test", "test");
}

int test_parallel_and_dependencies() {
  Fixture fx;
  loom::schedule::Scheduler sched(fx.tasks, 2);

  const std::string a_id = create_task(fx.tasks, "a");
  const std::string b_id = create_task(fx.tasks, "b");
  const std::string c_id = create_task(fx.tasks, "c");
  approve_task(fx.tasks, a_id);
  approve_task(fx.tasks, b_id);
  approve_task(fx.tasks, c_id);

  std::atomic<int> peak{0};
  std::atomic<int> current{0};
  auto run_parallel = [&](int delay_ms) {
    return [&, delay_ms](loom::schedule::WorkerContext& ctx) {
      current.fetch_add(1);
      peak.store(std::max(current.load(), peak.load()));
      std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
      if (ctx.checkpoint) {
        ctx.checkpoint("cp");
      }
      current.fetch_sub(1);
      return loom::schedule::WorkerResult{true, "ok"};
    };
  };

  loom::schedule::ExecutionRequest req_b;
  req_b.task_id = b_id;
  req_b.worker_name = "b";
  req_b.dependencies = {a_id};
  sched.submit(req_b, std::make_unique<LambdaWorker>(
                          "b", [](loom::schedule::WorkerContext&) {
                            return loom::schedule::WorkerResult{true, "ok"};
                          }));

  loom::schedule::ExecutionRequest req_a;
  req_a.task_id = a_id;
  req_a.worker_name = "a";
  req_a.recipe_id = "r1";
  req_a.recipe_version = 2;
  sched.submit(req_a, std::make_unique<LambdaWorker>("a", run_parallel(150)));

  loom::schedule::ExecutionRequest req_c;
  req_c.task_id = c_id;
  req_c.worker_name = "c";
  sched.submit(req_c, std::make_unique<LambdaWorker>("c", run_parallel(150)));

  loom::schedule::Scheduler::RunReport report = sched.run_until_idle();
  bool b_after_a = false;
  for (const auto& t : fx.tasks.load_all()) {
    if (t.task_id == b_id && t.state == loom::task::TaskState::Completed) {
      b_after_a = true;
    }
  }
  std::printf(
      "parallel/deps: completed=%d failed=%d remaining=%d peak=%d budget=%d\n",
      report.completed, report.failed, report.remaining, peak.load(),
      sched.max_concurrent());
  bool ok = report.completed == 3 && report.remaining == 0 &&
            sched.max_concurrent() == 2 && peak.load() >= 2 && b_after_a;
  std::printf("test_parallel_and_dependencies: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

int test_state_persistence_and_recovery() {
  Fixture fx;
  const std::string id = create_task(fx.tasks, "persist");
  approve_task(fx.tasks, id);

  loom::schedule::Scheduler sched(fx.tasks, 1, &fx.events);
  loom::schedule::ExecutionRequest req;
  req.task_id = id;
  req.worker_name = "persist";
  sched.submit(req, std::make_unique<LambdaWorker>(
                        "persist", [](loom::schedule::WorkerContext&) {
                          return loom::schedule::WorkerResult{true, "ok"};
                        }));
  const auto report = sched.run_until_idle();

  loom::task::Task persisted;
  fx.tasks.load_task(id, persisted);
  bool ok = report.completed == 1 &&
            persisted.state == loom::task::TaskState::Completed;

  // Restart recovery: a persisted RUNNING task must become RecoveryRequired.
  const std::string running_id = create_task(fx.tasks, "running");
  fx.tasks.transition_task(running_id, loom::task::TaskState::Draft,
                           loom::task::TaskState::Validating, "submitted", "test");
  fx.tasks.transition_task(running_id, loom::task::TaskState::Validating,
                           loom::task::TaskState::Ready, "validated", "test");
  fx.tasks.transition_task(running_id, loom::task::TaskState::Ready,
                           loom::task::TaskState::Approved, "approved", "test");
  fx.tasks.transition_task(running_id, loom::task::TaskState::Approved,
                           loom::task::TaskState::Queued, "queued", "test");
  fx.tasks.transition_task(running_id, loom::task::TaskState::Queued,
                           loom::task::TaskState::Running, "dispatched", "test");

  loom::schedule::Scheduler restarted(fx.tasks, 1);
  const auto recovery = restarted.recover();
  loom::task::Task running_task;
  fx.tasks.load_task(running_id, running_task);
  ok = ok && recovery.recovery_required == 1 &&
       running_task.state == loom::task::TaskState::RecoveryRequired;
  std::printf("persist/recovery: completed=%d recovery_required=%d\n",
              report.completed, recovery.recovery_required);
  std::printf("test_state_persistence_and_recovery: %s\n",
              ok ? "PASS" : "FAIL");
  return ok;
}

int test_timeline_and_gpu() {
  Fixture fx;
  loom::schedule::Timeline timeline(fx.events);
  for (int i = 1; i <= 5; ++i) {
    loom::platform::EventEnvelope e;
    e.event_id = "e" + std::to_string(i);
    e.event_type = "test.event";
    e.occurred_at_ms = i * 1000;
    e.source_id = "loom-brain";
    fx.events.add_event(e);
  }
  const auto live = timeline.live(10);
  const auto history = timeline.history(2000, 6000);
  bool ok = live.size() == 5 && history.size() == 4 &&
            history.front().occurred_at_ms < history.back().occurred_at_ms;

  // P8.3/P8.7-F: history must use a time-range query, not a fixed recent
  // count. More than 1000 events must still expose the oldest range.
  for (int i = 0; i < 1200; ++i) {
    loom::platform::EventEnvelope e;
    e.event_id = "long-" + std::to_string(i);
    e.event_type = "long.history";
    e.occurred_at_ms = 100000 + i;
    e.source_id = "loom-test";
    fx.events.add_event(e);
  }
  const auto old_history = timeline.history(100000, 100100);
  ok = ok && old_history.size() == 101 &&
       old_history.front().event_id == "long-0" &&
       old_history.back().event_id == "long-100";

  loom::schedule::GpuResourceManager gpu;
  gpu.probe();
  const auto cap = gpu.capability();
  std::printf("timeline live=%zu history=%zu gpu available=%d driver=%s\n",
              live.size(), history.size(), (int)cap.available,
              cap.driver.c_str());
  ok = ok && (cap.available || !cap.driver.empty());
  std::printf("test_timeline_and_gpu: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

int test_cancel_and_timeout() {
  Fixture fx;
  loom::schedule::Scheduler sched(fx.tasks, 1, &fx.events);

  const std::string cancelled_id = create_task(fx.tasks, "cancel");
  approve_task(fx.tasks, cancelled_id);
  loom::schedule::ExecutionRequest cancel_req;
  cancel_req.task_id = cancelled_id;
  cancel_req.worker_name = "cancel";
  sched.submit(cancel_req, std::make_unique<LambdaWorker>(
                               "cancel", [](loom::schedule::WorkerContext&) {
                                 return loom::schedule::WorkerResult{true, "ok"};
                               }));
  const bool cancelled = sched.cancel(cancelled_id);
  sched.run_until_idle();
  loom::task::Task cancelled_task;
  fx.tasks.load_task(cancelled_id, cancelled_task);

  const std::string timeout_id = create_task(fx.tasks, "timeout");
  approve_task(fx.tasks, timeout_id);
  loom::schedule::ExecutionRequest timeout_req;
  timeout_req.task_id = timeout_id;
  timeout_req.worker_name = "timeout";
  timeout_req.timeout_ms = 50;
  sched.submit(timeout_req, std::make_unique<LambdaWorker>(
                                "timeout", [](loom::schedule::WorkerContext& ctx) {
                                  for (int i = 0; i < 100; ++i) {
                                    if (ctx.cancelled.load()) {
                                      return loom::schedule::WorkerResult{
                                          false, "", "cancelled", false};
                                    }
                                    std::this_thread::sleep_for(
                                        std::chrono::milliseconds(10));
                                  }
                                  return loom::schedule::WorkerResult{true, "ok"};
                                }));
  const auto report = sched.run_until_idle();
  loom::task::Task timeout_task;
  fx.tasks.load_task(timeout_id, timeout_task);

  std::vector<loom::platform::EventEnvelope> events;
  fx.events.load_events(100, events);
  bool has_cancel_event = false;
  bool has_timeout_event = false;
  for (const auto& event : events) {
    has_cancel_event = has_cancel_event || event.event_type == "scheduler.cancelled";
    has_timeout_event = has_timeout_event || event.event_type == "scheduler.timeout";
  }
  const bool ok = cancelled &&
                  cancelled_task.state == loom::task::TaskState::Cancelled &&
                  timeout_task.state == loom::task::TaskState::Timeout &&
                  report.timeout == 1 && has_cancel_event && has_timeout_event;
  std::printf("cancel/timeout: cancelled=%d timeout=%d events=%d/%d\n",
              (int)cancelled_task.state, (int)timeout_task.state,
              (int)has_cancel_event, (int)has_timeout_event);
  std::printf("test_cancel_and_timeout: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

int test_worker_factory_and_result() {
  Fixture fx;
  const std::string id = create_task(fx.tasks, "factory");
  approve_task(fx.tasks, id);
  loom::schedule::Scheduler sched(fx.tasks, 1, &fx.events);
  sched.set_worker_factory(
      [](const loom::schedule::ExecutionRequest&,
         const loom::task::Task&) -> std::unique_ptr<loom::schedule::Worker> {
        return std::make_unique<LambdaWorker>(
            "factory", [](loom::schedule::WorkerContext&) {
              return loom::schedule::WorkerResult{true, "looked-up", "", false};
            });
      });
  loom::schedule::ExecutionRequest req;
  req.task_id = id;
  req.correlation_id = "corr-factory";
  const bool submitted = sched.submit(req);
  const auto report = sched.run_until_idle();
  loom::task::Task task;
  fx.tasks.load_task(id, task);
  const bool ok = submitted && report.completed == 1 &&
                  task.state == loom::task::TaskState::Completed &&
                  task.execution == "factory" && task.result == "looked-up";
  std::printf("worker factory: submitted=%d execution=%s result=%s\n",
              (int)submitted, task.execution.c_str(), task.result.c_str());
  std::printf("test_worker_factory_and_result: %s\n", ok ? "PASS" : "FAIL");
  return ok;
}

}  // namespace

int main() {
  int rc = 0;
  if (!test_workflow_validation()) rc = 1;
  if (!test_parallel_and_dependencies()) rc = 1;
  if (!test_state_persistence_and_recovery()) rc = 1;
  if (!test_timeline_and_gpu()) rc = 1;
  if (!test_cancel_and_timeout()) rc = 1;
  if (!test_worker_factory_and_result()) rc = 1;
  return rc;
}
