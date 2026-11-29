#include "loom/platform/event_store.h"

#include <sqlite3.h>

#include <cstdio>
#include <mutex>
#include <vector>

namespace loom::platform {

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
  sqlite3_exec(db_,
               "PRAGMA journal_mode=WAL;", nullptr, nullptr, nullptr);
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
  return true;
}

void EventStore::close() {
  if (db_ != nullptr) {
    sqlite3_close(db_);
    db_ = nullptr;
  }
}

bool EventStore::add_event(const EventEnvelope& event) {
  if (db_ == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  sqlite3_stmt* stmt = nullptr;
  const char* table = "loom_events";
  const char* f_event_id = "event_id";
  const char* f_type = "event_type";
  const char* f_version = "schema_version";
  const char* f_time = "occurred_at_ms";
  const char* f_payload = "payload";
  const char* f_source = "source_id";
  const char* f_sev = "severity";

  std::string sev = severity_to_text(event.severity);
  const char* str_payload = event.payload.c_str();
  const char* str_source = event.source_id.c_str();
  const char* str_type = event.event_type.c_str();

  std::string schema_sql =
      std::string("INSERT OR REPLACE INTO ") + table + " (" + f_event_id + "," +
      f_type + "," + f_version + "," + f_time + "," + f_payload + "," + f_source +
      "," + f_sev + ") VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7);";

  int rc = sqlite3_prepare_v2(db_, schema_sql.c_str(), -1, &stmt, nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: add_event prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    return false;
  }
  sqlite3_bind_text(stmt, 1, event.event_id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 2, str_type, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(stmt, 3, event.schema_version);
  sqlite3_bind_int(stmt, 4, event.occurred_at_ms);
  sqlite3_bind_text(stmt, 5, str_payload, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 6, str_source, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 7, sev.c_str(), -1, SQLITE_TRANSIENT);

  rc = sqlite3_step(stmt);
  if (rc != SQLITE_DONE) {
    std::fprintf(stderr, "loom-platform: add_event step failed: %s\n",
                 sqlite3_errmsg(db_));
    sqlite3_finalize(stmt);
    return false;
  }
  sqlite3_finalize(stmt);
  return true;
}

int EventStore::load_events(int n, std::vector<EventEnvelope>& out) const {
  if (db_ == nullptr) {
    return 0;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<EventEnvelope> events;
  events.reserve(n + 1);
  const char* sql =
      "SELECT event_id, event_type, schema_version, occurred_at_ms, payload, "
      "source_id, severity FROM loom_events ORDER BY rowid DESC LIMIT ?1;";
  sqlite3_stmt* stmt = nullptr;
  int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-platform: load_events prepare failed: %s\n",
                 sqlite3_errmsg(db_));
    return 0;
  }
  sqlite3_bind_int(stmt, 1, n);
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    EventEnvelope event;
    event.event_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
    event.event_type = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
    event.schema_version = sqlite3_column_int(stmt, 2);
    event.occurred_at_ms = sqlite3_column_int64(stmt, 3);
    event.payload = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
    event.source_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
    event.severity = severity_from_text(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6)));
    events.push_back(std::move(event));
  }
  sqlite3_finalize(stmt);
  out = std::move(events);
  return out.size();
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

Severity severity_from_text(const char* text) {
  if (std::string(text).empty()) return Severity::Info;
  if (std::string(text) == "warning") return Severity::Warning;
  if (std::string(text) == "error") return Severity::Error;
  if (std::string(text) == "critical") return Severity::Critical;
  return Severity::Info;
}

}  // namespace loom::platform
