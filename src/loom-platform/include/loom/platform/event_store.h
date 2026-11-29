#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "loom/platform/event.h"

struct sqlite3;

namespace loom::platform {

// Severity <-> text conversions used by the persistence layer.
const char* severity_to_text(const Severity& severity);
Severity severity_from_text(const char* text);

// Minimal SQLite-backed event store (docs/12 Persistence: events versioned,
// deduped, replayable). WAL mode, single writer, schema versioned.
class EventStore {
 public:
  EventStore() = default;
  ~EventStore();

  EventStore(const EventStore&) = delete;
  EventStore& operator=(const EventStore&) = delete;

  // Opens (or creates) the SQLite database with the events table.
  bool open(const std::string& path);
  void close();

  // Appends an event in a single transaction; returns false on error.
  bool add_event(const EventEnvelope& event);

  // Loads the most recent n events (for recovery / patrol); returns count.
  int load_events(int n, std::vector<EventEnvelope>& out) const;

 private:
  sqlite3* db_ = nullptr;
  std::string path_;
  mutable std::mutex mutex_;
};

}  // namespace loom::platform
