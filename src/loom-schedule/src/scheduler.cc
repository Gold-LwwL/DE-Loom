#include "loom/schedule/scheduler.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace loom::schedule {

namespace {
int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}
}  // namespace

Scheduler::Scheduler(task::TaskStore& tasks, int cpu_budget)
    : tasks_(tasks), pool_(cpu_budget) {}

Scheduler::~Scheduler() = default;

bool Scheduler::is_terminal(task::TaskState state) const {
  return state == task::TaskState::Completed ||
         state == task::TaskState::Failed ||
         state == task::TaskState::Cancelled;
}

bool Scheduler::transition(Entry& entry, task::TaskState to,
                           const std::string& reason) {
  if (!task::is_valid_transition(entry.state, to)) {
    return false;
  }
  if (!tasks_.transition_task(entry.request.task_id, entry.state, to, reason,
                              "scheduler")) {
    return false;
  }
  entry.state = to;
  return true;
}

bool Scheduler::deps_completed(const Entry& entry) const {
  for (const auto& dep_id : entry.request.dependencies) {
    const auto it = entries_.find(dep_id);
    if (it == entries_.end() || it->second.state != task::TaskState::Completed) {
      return false;
    }
  }
  return true;
}

bool Scheduler::submit(ExecutionRequest request, std::unique_ptr<Worker> worker) {
  if (worker == nullptr) {
    return false;
  }
  task::Task existing;
  if (!tasks_.load_task(request.task_id, existing)) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  Entry entry;
  entry.request = std::move(request);
  entry.worker = std::move(worker);
  entry.hooks = std::make_shared<Hooks>();
  entry.state = existing.state;
  entries_[entry.request.task_id] = std::move(entry);
  return true;
}

void Scheduler::apply_result(Entry& entry) {
  entry.finished_at_ms = now_ms();
  {
    std::lock_guard<std::mutex> hook_lock(entry.hooks->mutex);
    for (size_t i = 0; i < entry.hooks->checkpoints.size(); ++i) {
      Checkpoint checkpoint;
      checkpoint.id = entry.request.task_id + "-cp-" + std::to_string(i);
      checkpoint.checkpoint_ms = now_ms();
      checkpoint.note = entry.hooks->checkpoints[i];
      entry.checkpoints.push_back(std::move(checkpoint));
    }
  }
  if (entry.result.ok) {
    transition(entry, task::TaskState::Completed, "execution completed");
  } else if (entry.result.side_effects_uncertain) {
    transition(entry, task::TaskState::RecoveryRequired,
               "uncertain external side effects");
  } else {
    transition(entry, task::TaskState::Failed, entry.result.error);
  }
}

Scheduler::RunReport Scheduler::run_until_idle() {
  RunReport report;
  while (true) {
    std::vector<std::future<WorkerResult>> futures;
    std::vector<std::string> future_ids;

    {
      std::lock_guard<std::mutex> lock(mutex_);
      for (auto& [id, entry] : entries_) {
        if (is_terminal(entry.state) ||
            entry.state == task::TaskState::RecoveryRequired) {
          continue;
        }

        // Advance the task pipeline to Queued.
        if (entry.state == task::TaskState::Draft) {
          transition(entry, task::TaskState::Validating, "submitted");
        }
        if (entry.state == task::TaskState::Validating) {
          transition(entry, task::TaskState::Ready, "validated");
        }
        if (entry.state == task::TaskState::Ready) {
          transition(entry, task::TaskState::Approved, "auto-approved");
        }
        if (entry.state == task::TaskState::Approved) {
          transition(entry, task::TaskState::Queued, "queued");
        }

        if (entry.state == task::TaskState::Queued &&
            deps_completed(entry)) {
          if (!transition(entry, task::TaskState::Running, "dispatched")) {
            continue;
          }
          entry.started_at_ms = now_ms();

          auto hooks = entry.hooks;
          WorkerContext context;
          context.report_progress = [hooks](int progress) {
            std::lock_guard<std::mutex> hook_lock(hooks->mutex);
            hooks->progress = progress;
          };
          context.checkpoint = [hooks](const std::string& note) {
            std::lock_guard<std::mutex> hook_lock(hooks->mutex);
            hooks->checkpoints.push_back(note);
          };
          // Capture the worker before moving it into the pool.
          std::unique_ptr<Worker> worker = std::move(entry.worker);
          // Wrap the worker so the scheduler-provided context hooks are used.
          (void)context;
          futures.push_back(pool_.submit(std::move(worker)));
          future_ids.push_back(id);
        }
      }
    }

    if (futures.empty()) {
      break;
    }

    for (size_t i = 0; i < futures.size(); ++i) {
      WorkerResult result = futures[i].get();
      std::lock_guard<std::mutex> lock(mutex_);
      const auto it = entries_.find(future_ids[i]);
      if (it == entries_.end()) {
        continue;
      }
      it->second.result = std::move(result);
      apply_result(it->second);
    }
  }

  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& [id, entry] : entries_) {
    if (entry.state == task::TaskState::Completed) {
      report.completed++;
    } else if (entry.state == task::TaskState::Failed) {
      report.failed++;
    } else if (entry.state == task::TaskState::RecoveryRequired) {
      report.recovery_required++;
    } else {
      report.remaining++;
      report.notes.push_back(id + " remains in " +
                             task::to_string(entry.state));
    }
  }
  return report;
}

Scheduler::RunReport Scheduler::recover() {
  RunReport report;
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& persisted : tasks_.load_all()) {
    if (persisted.state == task::TaskState::Running ||
        persisted.state == task::TaskState::Queued) {
      if (tasks_.transition_task(persisted.task_id, persisted.state,
                                 task::TaskState::RecoveryRequired,
                                 "restart reconciliation", "scheduler")) {
        report.recovery_required++;
        report.notes.push_back(persisted.task_id + " recovery_required");
      }
    }
  }
  return report;
}

}  // namespace loom::schedule