#pragma once

#include <future>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "loom/platform/event.h"
#include "loom/schedule/recipes.h"
#include "loom/schedule/worker.h"
#include "loom/schedule/worker_registry.h"
#include "loom/schedule/worker_pool.h"
#include "loom/task/task_store.h"

namespace loom::platform {
class EventStore;
}

namespace loom::schedule {

// One execution request: a task id, its worker, dependencies and immutable
// definition binding (recipe/workflow versions).
struct ExecutionRequest {
  std::string task_id;
  std::string worker_name;
  std::string execution_type;
  std::string request_text;
  std::string priority = "normal";
  int64_t created_at_ms = 0;
  std::map<std::string, std::string> parameters;
  std::vector<std::string> dependencies;
  ResourceRequest resources;
  std::string recipe_id;
  uint32_t recipe_version = 1;
  std::string workflow_id;
  std::string correlation_id;
  std::string causation_id;
  int64_t timeout_ms = 0;
};

// Minimal Scheduler (docs/09): queues executions, respects dependencies and a
// CPU budget, transitions Task states through the TaskStore, and never
// executes business logic itself (workers do the work).
class Scheduler {
 public:
  Scheduler(task::TaskStore& tasks, int cpu_budget = 4,
            loom::platform::EventStore* events = nullptr);
  ~Scheduler();

  Scheduler(const Scheduler&) = delete;
  Scheduler& operator=(const Scheduler&) = delete;

  // Registers an execution (task must exist; worker must be non-null).
  bool submit(ExecutionRequest request, std::unique_ptr<Worker> worker);

  // Worker selection is part of scheduling: the factory receives the task and
  // request and returns the worker responsible for that business operation.
  using WorkerFactory =
      std::function<std::unique_ptr<Worker>(const ExecutionRequest&,
                                            const task::Task&)>;
  void set_worker_factory(WorkerFactory factory);

  WorkerRegistry& registry() { return registry_; }
  const WorkerRegistry& registry() const { return registry_; }

  // Submits an approved task using the registered worker factory.
  bool submit(ExecutionRequest request);

  struct RunReport {
    int completed = 0;
    int failed = 0;
    int timeout = 0;
    int recovery_required = 0;
    int remaining = 0;
    std::vector<std::string> notes;
  };

  // Runs the scheduling loop until every submitted execution reaches a
  // terminal state (or no progress is possible).
  RunReport run_until_idle();

  // Restart reconciliation: executions that were RUNNING/QUEUED in persisted
  // Task state move to RecoveryRequired (side effects must be confirmed before
  // any retry, docs/12 §5). Does not rerun workers.
  RunReport recover();

  // Cooperative cancellation. Running workers observe the cancelled flag;
  // queued/approved tasks transition directly to Cancelled.
  bool cancel(const std::string& task_id);

  int max_concurrent() const { return pool_.max_concurrent(); }

 private:
  struct Hooks {
    std::mutex mutex;
    std::vector<std::string> checkpoints;
    int progress = 0;
  };

  struct Entry {
    ExecutionRequest request;
    std::unique_ptr<Worker> worker;
    std::shared_ptr<Hooks> hooks;
    std::shared_ptr<WorkerContext> context;
    task::TaskState state = task::TaskState::Draft;
    bool cancelled = false;
    bool timed_out = false;
    std::vector<Checkpoint> checkpoints;
    WorkerResult result;
    int64_t started_at_ms = 0;
    int64_t finished_at_ms = 0;
  };

  bool transition(Entry& entry, task::TaskState to, const std::string& reason);
  bool deps_completed(const Entry& entry) const;
  bool is_terminal(task::TaskState state) const;
  void apply_result(Entry& entry);
  void emit_event(const std::string& type, const std::string& payload,
                  const std::string& correlation_id = "",
                  const std::string& causation_id = "");

  task::TaskStore& tasks_;
  loom::platform::EventStore* events_ = nullptr;
  WorkerFactory worker_factory_;
  WorkerRegistry registry_;
  WorkerPool pool_;
  mutable std::mutex mutex_;
  mutable std::mutex event_mutex_;
  std::atomic<uint64_t> event_sequence_{0};
  std::map<std::string, Entry> entries_;
};

}  // namespace loom::schedule
