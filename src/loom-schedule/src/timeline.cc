#include "loom/schedule/timeline.h"

#include <algorithm>

#include "loom/platform/event_store.h"

namespace loom::schedule {

Timeline::Timeline(loom::platform::EventStore& events) : store_(events) {}

std::vector<loom::platform::EventEnvelope> Timeline::live(int max_events) {
  std::vector<loom::platform::EventEnvelope> events;
  store_.load_events(max_events, events);
  return events;  // load_events returns most recent first
}

std::vector<loom::platform::EventEnvelope> Timeline::history(int64_t from_ms,
                                                              int64_t to_ms) const {
  // P8.3: query the requested time range directly. A fixed recent-count
  // limit would silently drop old history once the event table grows.
  std::vector<loom::platform::EventEnvelope> window;
  store_.load_events_range(from_ms, to_ms, window);
  return window;
}

int Timeline::window_count(int64_t from_ms, int64_t to_ms) const {
  return static_cast<int>(history(from_ms, to_ms).size());
}

}  // namespace loom::schedule