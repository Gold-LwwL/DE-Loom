#pragma once

#include <cstdint>
#include <vector>

#include "loom/platform/event.h"

namespace loom::platform {
class EventStore;
}

namespace loom::schedule {

// Temporal views (docs/08/12): event time, planned time, actual time,
// observation time. Live view = recent events (observed_at order);
// History view = events within a time range, sorted ascending.
class Timeline {
 public:
  explicit Timeline(loom::platform::EventStore& events);

  // Most recent events first.
  std::vector<loom::platform::EventEnvelope> live(int max_events = 50);

  // Events with occurred_at_ms in [from_ms, to_ms], ascending.
  std::vector<loom::platform::EventEnvelope> history(
      int64_t from_ms, int64_t to_ms) const;

  // Count of events in the window.
  int window_count(int64_t from_ms, int64_t to_ms) const;

 private:
  loom::platform::EventStore& store_;
};

}  // namespace loom::schedule
