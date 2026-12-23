#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "loom/platform/event.h"
#include "loom/platform/schema_migration.h"

struct sqlite3;

namespace loom::platform {

class EventBus;

// Severity <-> text conversions used by the persistence layer.
const char* severity_to_text(const Severity& severity);
Severity severity_from_text(const char* text);

// Minimal SQLite-backed event store (docs/12 Persistence: events versioned,
// deduped, replayable). WAL mode, single writer, schema versioned.
class EventStore : public SchemaStore {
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

  // Bridges persisted events to the session EventBus. The store does not own
  // the bus; passing nullptr disables publication.
  void set_event_bus(EventBus* bus);

  // Loads the most recent n events (for recovery / patrol); returns count.
  int load_events(int n, std::vector<EventEnvelope>& out) const;

  // Loads events whose occurred_at_ms falls in [start_ms, end_ms] (inclusive),
  // ordered ascending by time. An empty event_type matches every type; a
  // non-empty value restricts the query to that type (uses the occurred_at
  // and event_type indexes). Returns the number of rows loaded.
  int load_events_range(int64_t start_ms, int64_t end_ms,
                        std::vector<EventEnvelope>& out,
                        const std::string& event_type = "") const;

  // Loads the most recent n events of one type (newest first). Used for
  // bounded recovery / patrol without scanning the whole table.
  int load_events_by_type(const std::string& event_type, int n,
                          std::vector<EventEnvelope>& out) const;

  // Loads events whose payload/correlation/causation contains the given id.
  int load_events_matching(const std::string& id,
                           std::vector<EventEnvelope>& out) const;

  // ADR-004: schema migration hooks (capability increment only).
  const char* store_name() const { return "EventStore"; }
  int64_t schema_version() const { return 2; }
  bool migrate(MigrationContext& ctx);
  bool restore_backup(const std::string& backup_path);
  const std::string& db_path() const { return path_; }

 private:
  sqlite3* db_ = nullptr;
  std::string path_;
  EventBus* bus_ = nullptr;
  mutable std::mutex mutex_;
};

}  // namespace loom::platform
