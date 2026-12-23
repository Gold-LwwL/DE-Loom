#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "loom/platform/event.h"

namespace loom::platform {

// Simple thread-safe event bus: publishes envelopes to subscribers and
// keeps an in-memory queue for replay. Duplicate event_ids are ignored.
class EventBus {
 public:
  using Handler = std::function<void(const EventEnvelope&)>;

  EventBus() = default;
  ~EventBus();

  EventBus(const EventBus&) = delete;
  EventBus& operator=(const EventBus&) = delete;

  // Subscribes a handler. Idempotent: handlers are appended to subscribers.
  void subscribe(const std::string& subscriber_id, Handler handler);

  // Removes every handler registered under subscriber_id. Safe to call from
  // module teardown; unknown ids are ignored.
  void unsubscribe(const std::string& subscriber_id);

  // Publishes an envelope to all subscribers and queues it for replay.
  void publish(const EventEnvelope& event);

  // Number of envelopes published (including duplicates skipped).
  uint64_t published_count() const;

 private:
  mutable std::mutex mutex_;
  std::vector<EventEnvelope> queue_;
  std::vector<std::pair<std::string, Handler>> subscribers_;
  uint64_t published_count_ = 0;
};

}  // namespace loom::platform
