#include "loom/platform/event_store.h"

#include <sqlite3.h>

#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

#include "loom/platform/event_bus.h"

namespace loom::platform {

namespace {

bool column_exists(sqlite3* db, const char* table, const char* column) {
  std::string sql = std::string("PRAGMA table_info(") + table + ");";
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  bool found = false;
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    const unsigned char* name = sqlite3_column_text(stmt, 1);
    if (name != nullptr && std::string(reinterpret_cast<const char*>(name)) == column) {
      found = true;
      break;
    }
  }
  sqlite3_finalize(stmt);
  return found;
}

}  // namespace

EventStore::~EventStore() { close(); }

bool EventStore::open(const std::string& path) {
  close();
  path_ = path;
  int rc = sqlite3_open_v2(path.c_str(), &db_,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
                                SQLITE_OPEN_FULLMUTEX,
                            nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: cannot open sqlite %s: %s\n",
                 path.c_str(), sqlite3_errmsg(db_));
    close();
    return false;
  }
  sqlite3_busy_timeout(db_, 2000);
  sqlite3_exec(db_, "PRAGMA journal_mode=WAL;", nullptr, nullptr, nullptr);
  sqlite3_exec(db_, "PRAGMA busy_timeout=2000;", nullptr, nullptr, nullptr);

  const char* schema =
      "CREATE TABLE IF NOT EXISTS loom_events ("
      "event_id TEXT PRIMARY KEY,"
      "event_type TEXT NOT NULL,"
      "schema_version INTEGER NOT NULL,"
      "occurred_at_ms INTEGER NOT NULL,"
      "payload TEXT NOT NULL,"
      "source_id TEXT NOT NULL,"
      "severity TEXT NOT NULL);";
  if (sqlite3_exec(db_, schema, nullptr, nullptr, nullptr) != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: schema create failed\n");
    return false;
  }
  ensure_column(db_, "loom_events", "observed_at_ms", "INTEGER NOT NULL DEFAULT 0");
  ensure_column(db_, "loom_events", "correlation_id", "TEXT NOT NULL DEFAULT ''");
  ensure_column(db_, "loom_events", "causation_id", "TEXT NOT NULL DEFAULT ''");
  sqlite3_exec(db_,
               "CREATE INDEX IF NOT EXISTS loom_events_occurred_idx "
               "ON loom_events(occurred_at_ms DESC);",
               nullptr, nullptr, nullptr);
  sqlite3_exec(db_,
               "CREATE INDEX IF NOT EXISTS loom_events_type_idx "
               "ON loom_events(event_type, occurred_at_ms);",
               nullptr, nullptr, nullptr);
  // ADR-004 version guard: register migration definitions and migrate up to
  // the current schema version on open (capability increment only).
  {
    MigrationDefinition def;
    def.store_name = "EventStore";
    def.target_version = 2;
    def.description = "event enrichment columns (observed/correlation/causation)";
    def.migrate_fn = [](MigrationContext& ctx) {
      ensure_column(ctx.db, "loom_events", "observed_at_ms",
                    "INTEGER NOT NULL DEFAULT 0");
      ensure_column(ctx.db, "loom_events", "correlation_id",
                    "TEXT NOT NULL DEFAULT ''");
      ensure_column(ctx.db, "loom_events", "causation_id",
                    "TEXT NOT NULL DEFAULT ''");
      return true;
    };
    std::vector<MigrationDefinition*> defs;
    defs.push_back(&def);
    register_migrations("EventStore", defs);
    register_store("EventStore", *this);
  }
  ensure_schema_migrated("EventStore", db_);
  return true;
}

void EventStore::close() {
  if (db_ != nullptr) {
    sqlite3_close(db_);
    db_ = nullptr;
  }
}

bool EventStore::add_event(const EventEnvelope& event) {
  EventBus* bus = nullptr;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_ == nullptr) {
      return false;
    }
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT OR REPLACE INTO loom_events ("
        "event_id, event_type, schema_version, occurred_at_ms, payload, source_id, "
        "severity, observed_at_ms, correlation_id, causation_id) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10);";
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
      std::fprintf(stderr, "loom-platform: add_event prepare failed: %s\n",
                   sqlite3_errmsg(db_));
      return false;
    }
    const std::string sev = severity_to_text(event.severity);
    sqlite3_bind_text(stmt, 1, event.event_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, event.event_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, event.schema_version);
    sqlite3_bind_int64(stmt, 4, event.occurred_at_ms);
    sqlite3_bind_text(stmt, 5, event.payload.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, event.source_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, sev.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 8, event.observed_at_ms);
    sqlite3_bind_text(stmt, 9, event.correlation_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 10, event.causation_id.c_str(), -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
      std::fprintf(stderr, "loom-platform: add_event step failed: %s\n",
                   sqlite3_errmsg(db_));
      return false;
    }
    bus = bus_;
  }
  if (bus != nullptr) {
    bus->publish(event);
  }
  return true;
}

void EventStore::set_event_bus(EventBus* bus) {
  std::lock_guard<std::mutex> lock(mutex_);
  bus_ = bus;
}

int EventStore::load_events(int n, std::vector<EventEnvelope>& out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr || n <= 0) {
    out.clear();
    return 0;
  }
  std::vector<EventEnvelope> events;
  events.reserve(static_cast<size_t>(n));
  const char* sql =
      "SELECT event_id, event_type, schema_version, occurred_at_ms, payload, "
      "source_id, severity, observed_at_ms, correlation_id, causation_id "
      "FROM loom_events ORDER BY rowid DESC LIMIT ?1;";
  sqlite3_stmt* stmt = nullptr;
  int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: load_events prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    out.clear();
    return 0;
  }
  sqlite3_bind_int(stmt, 1, n);
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    EventEnvelope event;
    auto text = [stmt](int col) -> std::string {
      const unsigned char* value = sqlite3_column_text(stmt, col);
      return value == nullptr ? std::string()
                              : std::string(reinterpret_cast<const char*>(value));
    };
    event.event_id = text(0);
    event.event_type = text(1);
    event.schema_version = sqlite3_column_int(stmt, 2);
    event.occurred_at_ms = sqlite3_column_int64(stmt, 3);
    event.payload = text(4);
    event.source_id = text(5);
    event.severity = severity_from_text(text(6).c_str());
    event.observed_at_ms = sqlite3_column_int64(stmt, 7);
    event.correlation_id = text(8);
    event.causation_id = text(9);
    events.push_back(std::move(event));
  }
  sqlite3_finalize(stmt);
  out = std::move(events);
  return static_cast<int>(out.size());
}

int EventStore::load_events_range(int64_t start_ms, int64_t end_ms,
                                  std::vector<EventEnvelope>& out,
                                  const std::string& event_type) const {
  std::lock_guard<std::mutex> lock(mutex_);
  out.clear();
  if (db_ == nullptr || end_ms < start_ms) {
    return 0;
  }
  const bool filter_type = !event_type.empty();
  const char* sql =
      filter_type
          ? "SELECT event_id, event_type, schema_version, occurred_at_ms, "
            "payload, source_id, severity, observed_at_ms, correlation_id, "
            "causation_id FROM loom_events WHERE occurred_at_ms >= ?1 AND "
            "occurred_at_ms <= ?2 AND event_type = ?3 "
            "ORDER BY occurred_at_ms ASC, rowid ASC;"
          : "SELECT event_id, event_type, schema_version, occurred_at_ms, "
            "payload, source_id, severity, observed_at_ms, correlation_id, "
            "causation_id FROM loom_events WHERE occurred_at_ms >= ?1 AND "
            "occurred_at_ms <= ?2 ORDER BY occurred_at_ms ASC, rowid ASC;";
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: load_events_range prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    return 0;
  }
  sqlite3_bind_int64(stmt, 1, start_ms);
  sqlite3_bind_int64(stmt, 2, end_ms);
  if (filter_type) {
    sqlite3_bind_text(stmt, 3, event_type.c_str(), -1, SQLITE_TRANSIENT);
  }
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    EventEnvelope event;
    auto text = [stmt](int col) -> std::string {
      const unsigned char* value = sqlite3_column_text(stmt, col);
      return value == nullptr ? std::string()
                              : std::string(reinterpret_cast<const char*>(value));
    };
    event.event_id = text(0);
    event.event_type = text(1);
    event.schema_version = sqlite3_column_int(stmt, 2);
    event.occurred_at_ms = sqlite3_column_int64(stmt, 3);
    event.payload = text(4);
    event.source_id = text(5);
    event.severity = severity_from_text(text(6).c_str());
    event.observed_at_ms = sqlite3_column_int64(stmt, 7);
    event.correlation_id = text(8);
    event.causation_id = text(9);
    out.push_back(std::move(event));
  }
  sqlite3_finalize(stmt);
  return static_cast<int>(out.size());
}

int EventStore::load_events_by_type(const std::string& event_type, int n,
                                    std::vector<EventEnvelope>& out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  out.clear();
  if (db_ == nullptr || n <= 0 || event_type.empty()) {
    return 0;
  }
  const char* sql =
      "SELECT event_id, event_type, schema_version, occurred_at_ms, payload, "
      "source_id, severity, observed_at_ms, correlation_id, causation_id "
      "FROM loom_events WHERE event_type = ?1 "
      "ORDER BY occurred_at_ms DESC, rowid DESC LIMIT ?2;";
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: load_events_by_type prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    return 0;
  }
  sqlite3_bind_text(stmt, 1, event_type.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(stmt, 2, n);
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    EventEnvelope event;
    auto text = [stmt](int col) -> std::string {
      const unsigned char* value = sqlite3_column_text(stmt, col);
      return value == nullptr ? std::string()
                              : std::string(reinterpret_cast<const char*>(value));
    };
    event.event_id = text(0);
    event.event_type = text(1);
    event.schema_version = sqlite3_column_int(stmt, 2);
    event.occurred_at_ms = sqlite3_column_int64(stmt, 3);
    event.payload = text(4);
    event.source_id = text(5);
    event.severity = severity_from_text(text(6).c_str());
    event.observed_at_ms = sqlite3_column_int64(stmt, 7);
    event.correlation_id = text(8);
    event.causation_id = text(9);
    out.push_back(std::move(event));
  }
  sqlite3_finalize(stmt);
  return static_cast<int>(out.size());
}

int EventStore::load_events_matching(const std::string& id,
                                     std::vector<EventEnvelope>& out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  out.clear();
  if (db_ == nullptr || id.empty()) {
    return 0;
  }
  const char* sql =
      "SELECT event_id, event_type, schema_version, occurred_at_ms, payload, "
      "source_id, severity, observed_at_ms, correlation_id, causation_id "
      "FROM loom_events WHERE payload LIKE '%' || ?1 || '%' "
      "OR correlation_id=?1 OR causation_id=?1 "
      "ORDER BY rowid ASC LIMIT 500;";
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return 0;
  }
  sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    EventEnvelope event;
    auto text = [stmt](int col) -> std::string {
      const unsigned char* value = sqlite3_column_text(stmt, col);
      return value == nullptr ? std::string()
                              : std::string(reinterpret_cast<const char*>(value));
    };
    event.event_id = text(0);
    event.event_type = text(1);
    event.schema_version = sqlite3_column_int(stmt, 2);
    event.occurred_at_ms = sqlite3_column_int64(stmt, 3);
    event.payload = text(4);
    event.source_id = text(5);
    event.severity = severity_from_text(text(6).c_str());
    event.observed_at_ms = sqlite3_column_int64(stmt, 7);
    event.correlation_id = text(8);
    event.causation_id = text(9);
    out.push_back(std::move(event));
  }
  sqlite3_finalize(stmt);
  return static_cast<int>(out.size());
}

const char* severity_to_text(const Severity& severity) {
  switch (severity) {
    case Severity::Info: return "info";
    case Severity::Warning: return "warning";
    case Severity::Error: return "error";
    case Severity::Critical: return "critical";
  }
  return "info";
}

bool EventStore::migrate(MigrationContext& ctx) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  // ADR-004 capability increment: ensure the event enrichment columns exist.
  ensure_column(db_, "loom_events", "observed_at_ms", "INTEGER NOT NULL DEFAULT 0");
  ensure_column(db_, "loom_events", "correlation_id", "TEXT NOT NULL DEFAULT ''");
  ensure_column(db_, "loom_events", "causation_id", "TEXT NOT NULL DEFAULT ''");
  return true;
}

bool EventStore::restore_backup(const std::string& backup_path) {
  if (db_ == nullptr || path_.empty()) {
    return false;
  }
  FILE* in = std::fopen(backup_path.c_str(), "rb");
  if (in == nullptr) {
    return false;
  }
  FILE* out = std::fopen(path_.c_str(), "wb");
  if (out == nullptr) {
    std::fclose(in);
    return false;
  }
  char buffer[8192];
  size_t n;
  while ((n = std::fread(buffer, 1, sizeof(buffer), in)) > 0) {
    std::fwrite(buffer, 1, n, out);
  }
  std::fclose(in);
  std::fclose(out);
  return true;
}

Severity severity_from_text(const char* text) {
  if (text == nullptr || std::string(text).empty()) return Severity::Info;
  if (std::string(text) == "warning") return Severity::Warning;
  if (std::string(text) == "error") return Severity::Error;
  if (std::string(text) == "critical") return Severity::Critical;
  return Severity::Info;
}

}  // namespace loom::platform
