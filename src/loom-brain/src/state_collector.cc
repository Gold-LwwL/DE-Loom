#include "loom/brain/state_collector.h"

#include <chrono>
#include <string>

namespace loom::brain {

namespace {

std::string payload_value(const std::string& payload, const std::string& key) {
  const std::string needle = key + "=";
  const std::size_t pos = payload.find(needle);
  if (pos == std::string::npos) {
    return {};
  }
  const std::size_t start = pos + needle.size();
  const std::size_t end = payload.find(' ', start);
  return payload.substr(start, end == std::string::npos ? std::string::npos
                                                        : end - start);
}

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

int payload_int(const std::string& payload, const std::string& key) {
  const std::string value = payload_value(payload, key);
  if (value.empty()) return 0;
  try {
    return std::stoi(value);
  } catch (...) {
    return 0;
  }
}

}  // namespace

StateCollector::~StateCollector() { unsubscribe(); }

void StateCollector::unsubscribe() {
  loom::platform::EventBus* bus = nullptr;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    bus = bus_;
    bus_ = nullptr;
  }
  if (bus != nullptr) {
    bus->unsubscribe("state_collector");
  }
}

void StateCollector::subscribe(loom::platform::EventBus& bus) {
  unsubscribe();
  std::lock_guard<std::mutex> lock(mutex_);
  bus_ = &bus;
  recent_.clear();
  total_events_ = 0;
  last_event_type_ = "";
  last_observed_ms_ = 0;
  applications_.clear();
  focus_app_.clear();
  active_tasks_ = 0;
  failed_tasks_ = 0;
  pending_tasks_ = 0;
  completed_tasks_ = 0;
  scheduler_state_.clear();
  workers_.clear();
  objects_.clear();
  object_index_state_.clear();
  monitors_.clear();
  object_count_ = 0;
  desktop_state_.clear();
  version_ = 0;
  bus.subscribe("state_collector",
                [this](const loom::platform::EventEnvelope& e) {
                  std::lock_guard<std::mutex> lock(mutex_);
                  ++total_events_;
                  recent_.push_back(e);
                  if (recent_.size() > kMaxRecent) {
                    recent_.pop_front();
                  }
                  last_event_type_ = e.event_type;
                  last_observed_ms_ = e.occurred_at_ms;
                  const std::string app = payload_value(e.payload, "app");
                  const std::string status =
                      payload_value(e.payload, "status");
                  if (e.event_type.rfind("application.", 0) == 0 ||
                      e.event_type == "app.lifecycle") {
                    if (!app.empty()) {
                      if (status == "Running" || status == "Started") {
                        applications_[app] = "Running";
                      } else if (status == "Crashed") {
                        applications_[app] = "Crashed";
                      } else if (status == "Exited" || status == "Stopped") {
                        applications_[app] = "Stopped";
                      }
                    }
                  }
                  if (e.event_type == "desktop.focus.changed" && !app.empty()) {
                    focus_app_ = app;
                  }
                  if (e.event_type == "task.created" ||
                      e.event_type == "brain.task.proposed") {
                    ++pending_tasks_;
                  }
                  if (e.event_type == "task.transition" ||
                      e.event_type == "scheduler.transition") {
                    const std::string to = payload_value(e.payload, "to");
                    if (to == "Completed") {
                      ++completed_tasks_;
                      if (pending_tasks_ > 0) --pending_tasks_;
                    } else if (to == "Failed" || to == "Timeout" ||
                               to == "Cancelled") {
                      ++failed_tasks_;
                      if (pending_tasks_ > 0) --pending_tasks_;
                    } else if (to == "Running" || to == "Queued") {
                      ++active_tasks_;
                    }
                  }
                  if (e.event_type == "scheduler.worker.registered") {
                    const std::string execution_type =
                        payload_value(e.payload, "execution_type");
                    if (!execution_type.empty()) {
                      WorkerSnapshot& worker = workers_[execution_type];
                      worker.execution_type = execution_type;
                      if (worker.name.empty()) worker.name = execution_type;
                      worker.state = "registered";
                    }
                  }
                  if (e.event_type == "worker.started") {
                    const std::string worker_name =
                        payload_value(e.payload, "worker");
                    const std::string execution_type =
                        payload_value(e.payload, "execution_type");
                    const std::string key =
                        execution_type.empty() ? worker_name : execution_type;
                    if (!key.empty()) {
                      WorkerSnapshot& worker = workers_[key];
                      worker.execution_type = key;
                      if (!worker_name.empty()) worker.name = worker_name;
                      worker.state = "running";
                      ++worker.active;
                    }
                  }
                  if (e.event_type == "worker.completed" ||
                      e.event_type == "worker.failed") {
                    const std::string worker_name =
                        payload_value(e.payload, "worker");
                    const std::string execution_type =
                        payload_value(e.payload, "execution_type");
                    const std::string key =
                        execution_type.empty() ? worker_name : execution_type;
                    if (!key.empty()) {
                      WorkerSnapshot& worker = workers_[key];
                      worker.execution_type = key;
                      if (!worker_name.empty()) worker.name = worker_name;
                      if (worker.active > 0) --worker.active;
                      const bool ok =
                          payload_value(e.payload, "ok") == "1";
                      if (e.event_type == "worker.completed" && ok) {
                        worker.state = "completed";
                        ++worker.completed;
                      } else {
                        worker.state = "failed";
                        ++worker.failed;
                      }
                    }
                  }
                  if (e.event_type.rfind("scheduler.", 0) == 0) {
                    scheduler_state_ = e.event_type;
                  }
                  if (e.event_type.rfind("object.", 0) == 0) {
                    object_index_state_ = e.event_type;
                    std::string object = payload_value(e.payload, "object");
                    if (object.empty()) {
                      object = payload_value(e.payload, "object_id");
                    }
                    if (e.event_type == "object.created" ||
                        e.event_type == "object.updated" ||
                        e.event_type == "object.deleted") {
                      if (!object.empty()) {
                        objects_[object] = e.event_type;
                      }
                      object_count_ = static_cast<int>(objects_.size());
                    } else if (e.event_type == "object.scan.completed") {
                      object_count_ = payload_int(e.payload, "count");
                    }
                  }
                  if (e.event_type == "desktop.monitor.changed") {
                    MonitorSnapshot monitor;
                    monitor.name = payload_value(e.payload, "monitor");
                    monitor.width = payload_int(e.payload, "width");
                    monitor.height = payload_int(e.payload, "height");
                    monitor.primary =
                        payload_value(e.payload, "primary") == "1";
                    monitor.status = payload_value(e.payload, "status");
                    bool replaced = false;
                    for (auto& existing : monitors_) {
                      if (existing.name == monitor.name) {
                        existing = monitor;
                        replaced = true;
                        break;
                      }
                    }
                    if (!replaced) monitors_.push_back(monitor);
                  }
                  if (e.event_type.rfind("desktop.", 0) == 0) {
                    desktop_state_ = e.event_type;
                  }
                  ++version_;
                });
}

StateCollector::Snapshot StateCollector::snapshot() const {
  std::lock_guard<std::mutex> lock(mutex_);
  Snapshot snapshot;
  snapshot.total_events = total_events_;
  snapshot.last_event_type = last_event_type_;
  snapshot.last_observed_ms = last_observed_ms_;
  snapshot.recent.assign(recent_.begin(), recent_.end());
  snapshot.applications = applications_;
  snapshot.focus_app = focus_app_;
  snapshot.active_tasks = active_tasks_;
  snapshot.failed_tasks = failed_tasks_;
  snapshot.pending_tasks = pending_tasks_;
  snapshot.completed_tasks = completed_tasks_;
  snapshot.scheduler_state = scheduler_state_;
  snapshot.workers = workers_;
  snapshot.objects = objects_;
  snapshot.object_index_state = object_index_state_;
  snapshot.monitors = monitors_;
  snapshot.object_count = object_count_;
  snapshot.desktop_state = desktop_state_;
  snapshot.snapshot_ms = now_ms();
  snapshot.version = version_;
  return snapshot;
}

}  // namespace loom::brain
