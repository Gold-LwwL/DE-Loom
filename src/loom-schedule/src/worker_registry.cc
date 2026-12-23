#include "loom/schedule/worker_registry.h"

#include <algorithm>
#include <utility>

#include "loom/schedule/scheduler.h"
#include "loom/task/task.h"

namespace loom::schedule {

bool WorkerRegistry::register_worker(const std::string& execution_type,
                                     Factory factory,
                                     RegisteredWorkerCapability capability) {
  if (execution_type.empty() || !factory) {
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& entry : workers_) {
      if (entry.first == execution_type) {
        return false;
      }
    }
    capability.execution_type = execution_type;
    if (capability.name.empty()) {
      capability.name = execution_type;
    }
    workers_.push_back({execution_type, {std::move(factory), capability}});
  }
  if (event_sink_) {
    event_sink_("scheduler.worker.registered",
                "execution_type=" + execution_type);
  }
  return true;
}

bool WorkerRegistry::unregister_worker(const std::string& execution_type) {
  bool removed = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto before = workers_.size();
    workers_.erase(
        std::remove_if(workers_.begin(), workers_.end(),
                       [&execution_type](const auto& entry) {
                         return entry.first == execution_type;
                       }),
        workers_.end());
    removed = workers_.size() != before;
  }
  if (removed && event_sink_) {
    event_sink_("scheduler.worker.unregistered",
                "execution_type=" + execution_type);
  }
  return removed;
}

bool WorkerRegistry::has_worker(const std::string& execution_type) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return std::any_of(workers_.begin(), workers_.end(),
                     [&execution_type](const auto& entry) {
                       return entry.first == execution_type;
                     });
}

std::unique_ptr<Worker> WorkerRegistry::create(
    const ExecutionRequest& request, const loom::task::Task& task) const {
  const std::string execution_type =
      !request.execution_type.empty() ? request.execution_type : task.execution;
  Factory factory;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& entry : workers_) {
      if (entry.first == execution_type && entry.second.factory) {
        factory = entry.second.factory;
        break;
      }
    }
  }
  return factory ? factory(request, task) : nullptr;
}

std::vector<RegisteredWorkerCapability> WorkerRegistry::capabilities() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<RegisteredWorkerCapability> result;
  result.reserve(workers_.size());
  for (const auto& entry : workers_) {
    result.push_back(entry.second.capability);
  }
  return result;
}

std::vector<std::string> WorkerRegistry::execution_types() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::string> result;
  result.reserve(workers_.size());
  for (const auto& entry : workers_) {
    result.push_back(entry.first);
  }
  return result;
}

void WorkerRegistry::set_event_sink(EventSink sink) {
  std::lock_guard<std::mutex> lock(mutex_);
  event_sink_ = std::move(sink);
}

}  // namespace loom::schedule
