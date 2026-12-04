#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct sqlite3;

namespace loom::platform {

// Migration context passed to migrate()/restore helpers (breaks a cycle
// between MigrationDefinition and SchemaStore, ADR-004).
struct MigrationContext {
  const char* store_name = "";
  int64_t version = 0;
  sqlite3* db = nullptr;
};

// One migration step (ADR-004).
struct MigrationDefinition {
  const char* store_name = "";
  int64_t target_version = 0;
  const char* description = "";
  // Store-provided migration implementation. Only adds capability (ADR-004):
  // no schema changes, no data loss, idempotent per version. An empty
  // callback is a no-op capability guard that succeeds without changing data.
  std::function<bool(MigrationContext&)> migrate_fn;
  bool migrate(MigrationContext& ctx) const {
    return migrate_fn ? migrate_fn(ctx) : true;
  }
};

// Storage interface used by the schema migration engine (ADR-004). Each
// store only increases capability via migrations; this keeps the platform
// migration engine decoupled from store internals.
class SchemaStore {
 public:
  virtual ~SchemaStore() = default;
  virtual const char* store_name() const = 0;
  // Database-level current schema version (ADR-004).
  virtual int64_t schema_version() const = 0;
  // Apply one migration definition (single store transaction). Returns false on
  // failure; the caller rolls back and restores the backup.
  virtual bool migrate(MigrationContext& ctx) = 0;
  // Restore a backup file into this store DB (failure-rollback path).
  virtual bool restore_backup(const std::string& backup_path) = 0;
  // Path of the store's SQLite database file (used by the restore path).
  virtual const std::string& db_path() const {
    static const std::string empty;
    return empty;
  }
};

struct SchemaVersionInfo {
  int64_t current_version = 0;  // 0 = no migration records yet
  bool has_migrations() const { return current_version != 0; }
};

// Ordered pending migrations (by target_version ascending). Each step owns
// its definition (no dangling pointers), ADR-004.
struct MigrationPlan {
  std::vector<std::pair<int64_t, MigrationDefinition>> steps;
};

// Versioned, transactional SQLite schema migration engine (ADR-004).
// Public API is exposed as free functions in namespace loom::platform; this
// keeps the migration engine decoupled from store internals while still being
// callable from any store/module translation unit.

SchemaStore* store_for(const char* store_name);

// Current schema version (max applied migration version; 0 if none).
int64_t current_version(sqlite3* db);

// Plan pending migrations for the store ordered by target_version.
MigrationPlan plan(const char* store_name, sqlite3* db);

// Ensure the migration record table exists for this store. Idempotent.
bool ensure_migration_table(sqlite3* db);

// Apply the plan in a single transaction; records each applied version and
// returns false (caller rolls back) if any step fails.
bool apply_plan(const char* store_name, sqlite3* db, MigrationPlan plan);

// Ensure this store is migrated up to its schema version. Idempotent. The
// store's migration definitions must already be registered via
// register_migrations(store_name, defs) (called at store open).
bool ensure_schema_migrated(const char* store_name, sqlite3* db);

// Register a store with the migration engine (called once at store open).
bool register_store(const char* store_name, SchemaStore& store);

// Register a store's migration definitions (called once at store open, before
// ensure_schema_migrated).
bool register_migrations(const char* store_name,
                         std::vector<MigrationDefinition*>& defs);

// Ensure a nullable/optional column exists in a table (schema migration
// helper; ADR-004 capability increment).
bool ensure_column(sqlite3* db, const char* table, const char* column,
                   const char* definition);

}  // namespace loom::platform
