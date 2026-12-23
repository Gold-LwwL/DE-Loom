#pragma once

#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "loom/platform/event_bus.h"
#include "loom/platform/event.h"

namespace loom::brain {

// Collects module/events into a bounded recent buffer with observation time
// and source metadata (docs/03 State Collector). No secrets are recorded.
class StateCollector {
 public:
  static constexpr size_t kMaxRecent = 256;

  // Subscribes a collector handler to the event bus.
  void subscribe(loom::platform::EventBus& bus);
  ~StateCollector();

  // Stops receiving events. subscribe() replaces an existing subscription.
  void unsubscribe();

  struct WorkerSnapshot {
    std::string execution_type;
    std::string name;
    std::string state;
    int active = 0;
    int completed = 0;
    int failed = 0;
  };

  struct MonitorSnapshot {
    std::string name;
    int width = 0;
    int height = 0;
    bool primary = false;
    std::string status;
  };

  struct Snapshot {
    size_t total_events = 0;
    std::string last_event_type;
    int64_t last_observed_ms = 0;
    std::vector<loom::platform::EventEnvelope> recent;
    std::map<std::string, std::string> applications;
    std::string focus_app;
    int active_tasks = 0;
    int failed_tasks = 0;
    int pending_tasks = 0;
    int completed_tasks = 0;
    std::string scheduler_state;
    std::map<std::string, WorkerSnapshot> workers;
    std::map<std::string, std::string> objects;
    std::string object_index_state;
    std::vector<MonitorSnapshot> monitors;
    int object_count = 0;
    std::string desktop_state;
    int64_t snapshot_ms = 0;
    uint64_t version = 0;
  };
  Snapshot snapshot() const;

 private:
  mutable std::mutex mutex_;
  std::deque<loom::platform::EventEnvelope> recent_;
  size_t total_events_ = 0;
  std::string last_event_type_;
  int64_t last_observed_ms_ = 0;
  std::map<std::string, std::string> applications_;
  std::string focus_app_;
  int active_tasks_ = 0;
  int failed_tasks_ = 0;
  int pending_tasks_ = 0;
  int completed_tasks_ = 0;
  std::string scheduler_state_;
  std::map<std::string, WorkerSnapshot> workers_;
  std::map<std::string, std::string> objects_;
  std::string object_index_state_;
  std::vector<MonitorSnapshot> monitors_;
  int object_count_ = 0;
  std::string desktop_state_;
  uint64_t version_ = 0;
  loom::platform::EventBus* bus_ = nullptr;
};

}  // namespace loom::brain
