#pragma once

#include <deque>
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

  struct Snapshot {
    size_t total_events = 0;
    std::string last_event_type;
    int64_t last_observed_ms = 0;
    std::vector<loom::platform::EventEnvelope> recent;
  };
  Snapshot snapshot() const;

 private:
  mutable std::mutex mutex_;
  std::deque<loom::platform::EventEnvelope> recent_;
  size_t total_events_ = 0;
  std::string last_event_type_;
  int64_t last_observed_ms_ = 0;
};

}  // namespace loom::brain
