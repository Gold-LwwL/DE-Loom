#include "loom/platform/event_bus.h"

#include <algorithm>
#include <cstdio>

namespace loom::platform {

EventBus::~EventBus() = default;

void EventBus::subscribe(const std::string& subscriber_id, Handler handler) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!handler) {
    return;
  }
  for (auto& subscriber : subscribers_) {
    if (subscriber.first == subscriber_id) {
      subscriber.second = std::move(handler);
      return;
    }
  }
  subscribers_.push_back({subscriber_id, std::move(handler)});
}

void EventBus::unsubscribe(const std::string& subscriber_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  subscribers_.erase(
      std::remove_if(subscribers_.begin(), subscribers_.end(),
                     [&subscriber_id](const auto& subscriber) {
                       return subscriber.first == subscriber_id;
                     }),
      subscribers_.end());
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
    try {
      handler(event);
    } catch (...) {
      // A subscriber failure must not prevent other subscribers from seeing
      // the event or corrupt the publisher's state.
    }
  }
}

uint64_t EventBus::published_count() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return published_count_;
}

}  // namespace loom::platform
