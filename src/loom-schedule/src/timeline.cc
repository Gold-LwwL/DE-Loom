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
  std::vector<loom::platform::EventEnvelope> all;
  store_.load_events(1000, all);
  std::vector<loom::platform::EventEnvelope> window;
  for (auto& event : all) {
    if (event.occurred_at_ms >= from_ms && event.occurred_at_ms <= to_ms) {
      window.push_back(event);
    }
  }
  std::sort(window.begin(), window.end(),
            [](const loom::platform::EventEnvelope& a,
               const loom::platform::EventEnvelope& b) {
              return a.occurred_at_ms < b.occurred_at_ms;
            });
  return window;
}

int Timeline::window_count(int64_t from_ms, int64_t to_ms) const {
  return static_cast<int>(history(from_ms, to_ms).size());
}

}  // namespace loom::schedule