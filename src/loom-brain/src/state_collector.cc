#include "loom/brain/state_collector.h"

#include <string>

namespace loom::brain {

void StateCollector::subscribe(loom::platform::EventBus& bus) {
  std::lock_guard<std::mutex> lock(mutex_);
  recent_.clear();
  total_events_ = 0;
  last_event_type_ = "";
  last_observed_ms_ = 0;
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
                });
}

StateCollector::Snapshot StateCollector::snapshot() const {
  std::lock_guard<std::mutex> lock(mutex_);
  Snapshot snapshot;
  snapshot.total_events = total_events_;
  snapshot.last_event_type = last_event_type_;
  snapshot.last_observed_ms = last_observed_ms_;
  snapshot.recent.assign(recent_.begin(), recent_.end());
  return snapshot;
}

}  // namespace loom::brain
