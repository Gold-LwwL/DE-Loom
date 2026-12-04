#include "loom/platform/schema_migration.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <sqlite3.h>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace loom::platform {

namespace {

std::mutex g_registry_mtx_;
std::mutex g_schema_migration_mtx_;
std::map<std::string, SchemaStore*> g_store_registry_;
std::map<std::string, std::vector<MigrationDefinition>> g_def_registry_;

std::string migration_id(const char* store_name, int64_t version) {
  return std::string(store_name) + ":" + std::to_string(version);
}

std::string column_name_prefix(const char* store_name) {
  return std::string(store_name) + ":";
}

bool column_exists(sqlite3* db, const char* table, const char* column) {
  std::string sql = "PRAGMA table_info(?1);";
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_text(stmt, 1, table, -1, SQLITE_TRANSIENT);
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

bool ensure_migration_table(sqlite3* db) {
  if (sqlite3_initialize() != SQLITE_OK) {
    return false;
  }
  const char* sql =
      "CREATE TABLE IF NOT EXISTS schema_migrations ("
      "migration_id TEXT PRIMARY KEY,"
      "version INTEGER NOT NULL,"
      "applied_at_ms INTEGER NOT NULL DEFAULT 0,"
      "note TEXT NOT NULL DEFAULT ''"
      ");";
  return sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
}

static int64_t store_current_version(const char* store_name,
                                      sqlite3* db) {
  // Internal helper called only from plan(), which already holds
  // g_schema_migration_mtx_; do not lock here (recursive mutex would risk
  // deadlock if extended).
  const char* sql =
      "SELECT MAX(version) FROM schema_migrations WHERE migration_id LIKE ?;";
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return 0;
  }
  sqlite3_bind_text(stmt, 1,
                    (column_name_prefix(store_name) + "%").c_str(), -1,
                    SQLITE_TRANSIENT);
  int64_t version = 0;
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    version = sqlite3_column_int(stmt, 0);
  }
  sqlite3_finalize(stmt);
  return version;
}

int64_t current_version(sqlite3* db) {
  std::lock_guard<std::mutex> lock(g_schema_migration_mtx_);
  const char* sql = "SELECT MAX(version) FROM schema_migrations;";
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return 0;
  }
  int64_t version = 0;
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    version = sqlite3_column_int(stmt, 0);
  }
  sqlite3_finalize(stmt);
  return version;
}

MigrationPlan plan(const char* store_name, sqlite3* db) {
  MigrationPlan result;
  std::lock_guard<std::mutex> lock(g_schema_migration_mtx_);
  int64_t current = store_current_version(store_name, db);
  const auto it = g_def_registry_.find(store_name);
  if (it == g_def_registry_.end()) {
    return MigrationPlan{};
  }
  const auto& defs = it->second;
  for (size_t i = 0; i < defs.size(); ++i) {
    const MigrationDefinition& def = defs[i];
    if (def.target_version > current) {
      std::pair<int64_t, MigrationDefinition> step;
      step.first = def.target_version;
      step.second = def;
      result.steps.emplace_back(std::move(step));
    }
  }
  std::sort(result.steps.begin(), result.steps.end(),
            [](const auto& a, const auto& b) {
              return a.first < b.first;
            });
  return result;
}

bool record_step(sqlite3* db, const char* store_name, int64_t version,
                 const char* note) {
  std::string id = migration_id(store_name, version);
  const char* sql =
      "INSERT OR IGNORE INTO schema_migrations "
      "(migration_id, version, applied_at_ms, note) "
      "VALUES (?1, ?2, ?3, ?4);";
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(stmt, 2, version);
  sqlite3_bind_int64(stmt, 3, 0);
  sqlite3_bind_text(stmt, 4, note, -1, SQLITE_TRANSIENT);
  const int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  return rc == SQLITE_DONE;
}

bool apply_plan(const char* store_name, sqlite3* db, MigrationPlan plan) {
  if (db == nullptr || plan.steps.empty()) {
    return true;
  }
  sqlite3_exec(db, "BEGIN;", nullptr, nullptr, nullptr);
  bool ok = true;
  std::lock_guard<std::mutex> lock(g_schema_migration_mtx_);
  for (const auto& step : plan.steps) {
    const MigrationDefinition& def = step.second;
    MigrationContext ctx{store_name, step.first, db};
    if (!def.migrate(ctx)) {
      ok = false;
      break;
    }
    if (!record_step(db, store_name, step.first, def.description)) {
      ok = false;
      break;
    }
  }
  sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr);
  return ok;
}

bool restore_backup(const char* store_name,
                    const std::string& backup_path) {
  if (backup_path.empty()) {
    return false;
  }
  SchemaStore* store = store_for(store_name);
  if (store == nullptr) {
    return false;
  }
  std::string backup_path_copy = backup_path;
  return store->restore_backup(backup_path_copy);
}

SchemaStore* store_for(const char* store_name) {
  std::lock_guard<std::mutex> lock(g_registry_mtx_);
  const auto it = g_store_registry_.find(store_name);
  return it == g_store_registry_.end() ? nullptr : it->second;
}

bool ensure_column(sqlite3* db, const char* table, const char* column,
                   const char* definition) {
  if (!column_exists(db, table, column)) {
    const std::string sql =
        std::string("ALTER TABLE ") + table + " ADD COLUMN " + column + " " +
        definition + ";";
    sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr);
  }
  return true;
}

bool ensure_schema_migrated(const char* store_name, sqlite3* db) {
  if (!ensure_migration_table(db)) {
    return false;
  }
  MigrationPlan result = plan(store_name, db);
  if (result.steps.empty()) {
    return true;
  }
  return apply_plan(store_name, db, result);
}

bool register_store(const char* store_name, SchemaStore& store) {
  std::lock_guard<std::mutex> lock(g_registry_mtx_);
  g_store_registry_[store_name] = &store;
  return true;
}

bool register_migrations(const char* store_name,
                         std::vector<MigrationDefinition*>& defs) {
  std::lock_guard<std::mutex> lock(g_registry_mtx_);
  auto& registered = g_def_registry_[store_name];
  registered.clear();
  for (const MigrationDefinition* def : defs) {
    if (def != nullptr && def->store_name == store_name) {
      registered.push_back(*def);
    }
  }
  return true;
}

}  // namespace loom::platform
