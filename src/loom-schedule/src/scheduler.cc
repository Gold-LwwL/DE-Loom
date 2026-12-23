#include "loom/schedule/scheduler.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "loom/platform/event_store.h"

namespace loom::schedule {

namespace {
int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}
}  // namespace

Scheduler::Scheduler(task::TaskStore& tasks, int cpu_budget,
                     loom::platform::EventStore* events)
    : tasks_(tasks), events_(events), pool_(cpu_budget) {
  registry_.set_event_sink(
      [this](const std::string& type, const std::string& payload) {
        emit_event(type, payload);
      });
}

Scheduler::~Scheduler() = default;

bool Scheduler::is_terminal(task::TaskState state) const {
  return state == task::TaskState::Completed ||
         state == task::TaskState::Failed ||
         state == task::TaskState::Timeout ||
         state == task::TaskState::Cancelled;
}

bool Scheduler::transition(Entry& entry, task::TaskState to,
                           const std::string& reason) {
  if (!task::is_valid_transition(entry.state, to)) {
    return false;
  }
  const std::string event_id =
      "task-transition-" + entry.request.task_id + "-" +
      std::to_string(now_ms()) + "-" +
      std::to_string(event_sequence_.fetch_add(1));
  if (!tasks_.transition_task(entry.request.task_id, entry.state, to, reason,
                              "scheduler", event_id,
                              entry.request.correlation_id,
                              entry.request.causation_id)) {
    return false;
  }
  emit_event("scheduler.transition",
             "task_id=" + entry.request.task_id + " from=" +
                 task::to_string(entry.state) + " to=" + task::to_string(to) +
                 " reason=" + reason,
             entry.request.correlation_id, entry.request.causation_id);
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
  if (existing.state != task::TaskState::Approved) {
    return false;
  }
  if (request.execution_type.empty()) {
    request.execution_type = existing.execution;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  Entry entry;
  entry.request = std::move(request);
  entry.worker = std::move(worker);
  entry.hooks = std::make_shared<Hooks>();
  entry.state = existing.state;
  const std::string task_id = entry.request.task_id;
  const std::string worker_name = entry.request.worker_name;
  const std::string correlation_id = entry.request.correlation_id;
  const std::string causation_id = entry.request.causation_id;
  entries_[task_id] = std::move(entry);
  emit_event("scheduler.submitted",
             "task_id=" + task_id + " worker=" + worker_name, correlation_id,
             causation_id);
  return true;
}

void Scheduler::set_worker_factory(WorkerFactory factory) {
  std::lock_guard<std::mutex> lock(mutex_);
  worker_factory_ = std::move(factory);
}

bool Scheduler::submit(ExecutionRequest request) {
  task::Task existing;
  if (!tasks_.load_task(request.task_id, existing)) {
    return false;
  }
  if (existing.state != task::TaskState::Approved) {
    return false;
  }
  if (request.execution_type.empty()) {
    request.execution_type = existing.execution;
  }
  std::unique_ptr<Worker> worker =
      registry_.create(request, existing);
  if (worker == nullptr) {
    WorkerFactory factory;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      factory = worker_factory_;
    }
    if (factory) {
      worker = factory(request, existing);
    }
  }
  if (worker == nullptr) {
    return false;
  }
  if (request.worker_name.empty()) {
    request.worker_name = worker->name();
  }
  return submit(std::move(request), std::move(worker));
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
  if (entry.cancelled) {
    transition(entry, task::TaskState::Cancelled, "cancelled by user");
    emit_event("scheduler.cancelled",
               "task_id=" + entry.request.task_id,
               entry.request.correlation_id, entry.request.causation_id);
  } else if (entry.timed_out) {
    transition(entry, task::TaskState::Timeout, "execution timeout");
    emit_event("scheduler.timeout",
               "task_id=" + entry.request.task_id,
               entry.request.correlation_id, entry.request.causation_id);
  } else if (entry.result.ok) {
    transition(entry, task::TaskState::Completed, "execution completed");
    emit_event("scheduler.completed",
               "task_id=" + entry.request.task_id + " output=" +
                   entry.result.output,
               entry.request.correlation_id, entry.request.causation_id);
  } else if (entry.result.side_effects_uncertain) {
    transition(entry, task::TaskState::RecoveryRequired,
               "uncertain external side effects");
    emit_event("scheduler.recovery_required",
               "task_id=" + entry.request.task_id + " error=" +
                   entry.result.error,
               entry.request.correlation_id, entry.request.causation_id);
  } else {
    transition(entry, task::TaskState::Failed, entry.result.error);
    emit_event("scheduler.failed",
               "task_id=" + entry.request.task_id + " error=" +
                   entry.result.error,
               entry.request.correlation_id, entry.request.causation_id);
    emit_event("worker.failed",
               "task_id=" + entry.request.task_id +
                   " worker=" + entry.request.worker_name +
                   " execution_type=" + entry.request.execution_type +
                   " ok=0 error=" + entry.result.error,
               entry.request.correlation_id, entry.request.causation_id);
  }
  const std::string execution_event =
      "task-exec-" + entry.request.task_id + "-" + std::to_string(now_ms());
  tasks_.record_execution(entry.request.task_id, entry.request.worker_name,
                          entry.result.output, entry.result.error, entry.state,
                          "scheduler", execution_event,
                          entry.request.correlation_id,
                          entry.request.causation_id);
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
        if (entry.state == task::TaskState::Approved) {
          transition(entry, task::TaskState::Queued, "queued");
          emit_event("scheduler.queued",
                     "task_id=" + entry.request.task_id,
                     entry.request.correlation_id,
                     entry.request.causation_id);
        }

        if (entry.state == task::TaskState::Queued &&
            deps_completed(entry)) {
          if (!transition(entry, task::TaskState::Running, "dispatched")) {
            continue;
          }
          entry.started_at_ms = now_ms();
          emit_event("scheduler.running",
                     "task_id=" + entry.request.task_id,
                     entry.request.correlation_id,
                     entry.request.causation_id);

          auto hooks = entry.hooks;
          auto context = std::make_shared<WorkerContext>();
          context->report_progress = [hooks](int progress) {
            std::lock_guard<std::mutex> hook_lock(hooks->mutex);
            hooks->progress = progress;
          };
          context->checkpoint = [hooks](const std::string& note) {
            std::lock_guard<std::mutex> hook_lock(hooks->mutex);
            hooks->checkpoints.push_back(note);
          };
          const std::string correlation_id = entry.request.correlation_id;
          const std::string causation_id = entry.request.causation_id;
          const std::string worker_name = entry.request.worker_name;
          const std::string execution_type = entry.request.execution_type;
          context->started = [this, id, worker_name, execution_type,
                              correlation_id, causation_id]() {
            emit_event("worker.started",
                       "task_id=" + id + " worker=" + worker_name +
                           " execution_type=" + execution_type,
                       correlation_id, causation_id);
          };
          entry.context = context;
          // Capture the worker before moving it into the pool.
          std::unique_ptr<Worker> worker = std::move(entry.worker);
          futures.push_back(pool_.submit(std::move(worker), context));
          future_ids.push_back(id);
        }
      }
    }

    if (futures.empty()) {
      break;
    }

    for (size_t i = 0; i < futures.size(); ++i) {
      std::unique_lock<std::mutex> lock(mutex_);
      const auto it = entries_.find(future_ids[i]);
      if (it == entries_.end()) {
        continue;
      }
      const int64_t timeout_ms = it->second.request.timeout_ms;
      const std::string task_id = future_ids[i];
      const std::string correlation_id = it->second.request.correlation_id;
      const std::string causation_id = it->second.request.causation_id;
      lock.unlock();
      if (timeout_ms > 0 &&
          futures[i].wait_for(std::chrono::milliseconds(
              timeout_ms)) == std::future_status::timeout) {
        lock.lock();
        const auto timed_out = entries_.find(task_id);
        if (timed_out == entries_.end() ||
            is_terminal(timed_out->second.state)) {
          continue;
        }
        if (timed_out->second.cancelled) {
          transition(timed_out->second, task::TaskState::Cancelled,
                     "cancelled by user");
          emit_event("scheduler.cancelled", "task_id=" + task_id,
                     correlation_id, causation_id);
          continue;
        }
        timed_out->second.timed_out = true;
        if (timed_out->second.context != nullptr) {
          timed_out->second.context->cancelled.store(true);
        }
        transition(timed_out->second, task::TaskState::Timeout,
                   "execution timeout");
        emit_event("scheduler.timeout",
                   "task_id=" + task_id, correlation_id, causation_id);
        continue;
      }
      WorkerResult result = futures[i].get();
      lock.lock();
      const auto completed = entries_.find(task_id);
      if (completed == entries_.end()) {
        continue;
      }
      completed->second.result = std::move(result);
      emit_event("worker.completed",
                 "task_id=" + task_id + " ok=" +
                     std::to_string(completed->second.result.ok ? 1 : 0) +
                     " worker=" + completed->second.request.worker_name +
                     " execution_type=" +
                     completed->second.request.execution_type +
                     " output=" + completed->second.result.output,
                 correlation_id, causation_id);
      apply_result(completed->second);
    }
  }

  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& [id, entry] : entries_) {
    if (entry.state == task::TaskState::Completed) {
      report.completed++;
    } else if (entry.state == task::TaskState::Failed) {
      report.failed++;
    } else if (entry.state == task::TaskState::Timeout) {
      report.timeout++;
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

bool Scheduler::cancel(const std::string& task_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = entries_.find(task_id);
  if (it == entries_.end() || is_terminal(it->second.state)) {
    return false;
  }
  it->second.cancelled = true;
  if (it->second.context != nullptr) {
    it->second.context->cancelled.store(true);
  }
  if (it->second.state != task::TaskState::Running) {
    transition(it->second, task::TaskState::Cancelled, "cancelled by user");
    emit_event("scheduler.cancelled", "task_id=" + task_id,
               it->second.request.correlation_id,
               it->second.request.causation_id);
  }
  return true;
}

void Scheduler::emit_event(const std::string& type, const std::string& payload,
                           const std::string& correlation_id,
                           const std::string& causation_id) {
  if (events_ == nullptr) {
    return;
  }
  loom::platform::EventEnvelope envelope;
  const int64_t now = now_ms();
  envelope.event_id = "scheduler-" + type + "-" + std::to_string(now) + "-" +
                      std::to_string(event_sequence_.fetch_add(1));
  envelope.event_type = type;
  envelope.schema_version = 1;
  envelope.occurred_at_ms = now;
  envelope.observed_at_ms = now;
  envelope.source_id = "loom-scheduler";
  envelope.correlation_id = correlation_id;
  envelope.causation_id = causation_id;
  envelope.payload = payload;
  envelope.severity = loom::platform::Severity::Info;
  events_->add_event(envelope);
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
