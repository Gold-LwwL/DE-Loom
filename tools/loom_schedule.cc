// P5 schedule CLI: capability probe, task lifecycle, dependency-parallel
// run with CPU budget, restart reconciliation, timeline views.
//
// Commands:
//   gpu                        -> probe GPU capability
//   add <name> [deps...]       -> create a task
//   state <task-id>            -> print task state (with transitions)
//   run <task-id> [dep...]     -> run one execution through the scheduler
//   recover                     -> reconcile persisted RUNNING/QUEUED tasks
//   timeline live|history      -> timeline views (event DB)

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#include "loom/platform/event_store.h"
#include "loom/schedule/gpu_manager.h"
#include "loom/schedule/scheduler.h"
#include "loom/schedule/timeline.h"
#include "loom/schedule/worker.h"
#include "loom/task/task_store.h"

namespace {

class CliWorker : public loom::schedule::Worker {
 public:
  CliWorker(std::string name, int delay_ms) : name_(std::move(name)), delay_(delay_ms) {}
  std::string name() const override { return name_; }
  loom::schedule::WorkerResult execute(loom::schedule::WorkerContext& ctx) override {
    for (int i = 0; i < delay_ && !ctx.cancelled; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (ctx.checkpoint) ctx.checkpoint("checkpoint");
    return loom::schedule::WorkerResult{true, "ok"};
  }

 private:
  std::string name_;
  int delay_;
};

}  // namespace

int main(int argc, char** argv) {
  const char* home = ::getenv("HOME");
  const std::string store_dir =
      std::string(home != nullptr ? home : ".") + "/.loom/state";
  std::error_code ec;
  std::filesystem::create_directories(store_dir, ec);

  loom::platform::EventStore events;
  events.open(store_dir + "/loom-events.db");
  loom::task::TaskStore tasks;
  tasks.open(store_dir + "/loom-tasks.db");
  loom::schedule::Scheduler sched(tasks, 2);

  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
  if (args.empty()) {
    std::fprintf(stderr, "usage: loom-schedule <gpu|add|state|run|recover|timeline> [args]\n");
    return 2;
  }
  const std::string cmd = args[0];

  if (cmd == "gpu") {
    loom::schedule::GpuResourceManager gpu;
    gpu.probe();
    const auto cap = gpu.capability();
    std::printf("gpu available=%d driver=%s name=%s\n", (int)cap.available,
                cap.driver.c_str(), cap.name.c_str());
    return 0;
  }

  if (cmd == "add") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: add <name>\n");
      return 2;
    }
    loom::task::Task task;
    task.identity = args[1];
    task.description = args[1];
    task.state = loom::task::TaskState::Draft;
    const std::string id = tasks.create_task(task, "cli");
    std::printf("created task %s\n", id.c_str());
    return 0;
  }

  if (cmd == "state") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: state <task-id>\n");
      return 2;
    }
    loom::task::Task task;
    if (!tasks.load_task(args[1], task)) {
      std::fprintf(stderr, "task %s not found\n", args[1].c_str());
      return 1;
    }
    std::printf("task %s state=%s progress=%d\n", task.task_id.c_str(),
                loom::task::to_string(task.state), task.progress);
    return 0;
  }

  if (cmd == "run") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: run <task-id> [dep...]\n");
      return 2;
    }
    loom::schedule::ExecutionRequest req;
    req.task_id = args[1];
    req.worker_name = "cli";
    for (size_t i = 2; i < args.size(); ++i) req.dependencies.push_back(args[i]);
    std::unique_ptr<loom::schedule::Worker> worker =
        std::make_unique<CliWorker>("cli", 50);
    if (!sched.submit(std::move(req), std::move(worker))) {
      std::fprintf(stderr, "submit failed (task not found?)\n");
      return 1;
    }
    const auto report = sched.run_until_idle();
    std::printf("run: completed=%d failed=%d remaining=%d\n",
                report.completed, report.failed, report.remaining);
    return 0;
  }

  if (cmd == "recover") {
    const auto report = sched.recover();
    std::printf("recover: recovery_required=%d\n", report.recovery_required);
    return 0;
  }

  if (cmd == "timeline") {
    const std::string view = args.size() > 1 ? args[1] : "live";
    loom::schedule::Timeline timeline(events);
    if (view == "live") {
      const auto live = timeline.live(20);
      std::printf("timeline live: %zu events\n", live.size());
      for (const auto& e : live) {
        std::printf("  %s type=%s at=%lld\n", e.event_id.c_str(),
                    e.event_type.c_str(), (long long)e.occurred_at_ms);
      }
      return 0;
    }
    if (view == "history") {
      const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
      const auto history = timeline.history(0, now);
      std::printf("timeline history: %zu events\n", history.size());
      return 0;
    }
    std::fprintf(stderr, "unknown view %s\n", view.c_str());
    return 2;
  }

  std::fprintf(stderr, "unknown command %s\n", cmd.c_str());
  return 2;
}
