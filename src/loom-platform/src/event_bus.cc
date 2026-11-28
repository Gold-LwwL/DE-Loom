#include "loom/platform/event_bus.h"

#include <algorithm>
#include <cstdio>

namespace loom::platform {

EventBus::~EventBus() = default;

void EventBus::subscribe(const std::string& subscriber_id, Handler handler) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (handler) {
    subscribers_.push_back({subscriber_id, std::move(handler)});
  }
}

void EventBus::publish(const EventEnvelope& event) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!event.event_id.empty()) {
      // Dedup by event id: idempotent delivery per docs/02.
      for (const auto& existing : queue_) {
        if (existing.event_id == event.event_id) {
          return;
        }
      }
    }
    queue_.push_back(event);
    ++published_count_;
  }
  std::vector<Handler> handlers;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    handlers.reserve(subscribers_.size());
    for (const auto& sub : subscribers_) {
      handlers.push_back(sub.second);
    }
  }
  for (const auto& handler : handlers) {
    handler(event);
  }
}

uint64_t EventBus::published_count() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return published_count_;
}

}  // namespace loom::platform
