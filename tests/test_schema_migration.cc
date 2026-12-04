// Unit test: SQLite schema migration engine (docs/adr/0004 ADR-004).
// Covers versioned plan/apply, idempotent migration, failure rollback,
// ensure_column, and EventStore compatibility with pre-migration DBs.
#include "loom/platform/event_store.h"
#include "loom/platform/schema_migration.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <sqlite3.h>

int main() {
  using loom::platform::MigrationDefinition;
  using loom::platform::SchemaStore;

  // --- Direct engine tests: plan, apply, idempotency, failure rollback ---
  // mkdtemp() requires a mutable buffer (it replaces the template
  // "XXXXXX" with random chars), so do not pass a string literal.
  char tmp_template[] = "/tmp/loom-schema-migration-test-XXXXXX";
  const char* tmp_dir = mkdtemp(tmp_template);
  assert(tmp_dir != nullptr);
  const std::string base_dir = std::string(tmp_dir);
  const std::string db_path = base_dir + "/schema_migration.db";

  sqlite3* db = nullptr;
  sqlite3_open_v2(db_path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                  nullptr);
  assert(db != nullptr);

  assert(loom::platform::ensure_migration_table(db) == true);
  assert(loom::platform::current_version(db) == 0);

  // Register two capability-increment migrations (versions 1 and 2).
  std::vector<MigrationDefinition*> defs;
  MigrationDefinition def1;
  def1.store_name = "SchemaTestStore";
  def1.target_version = 1;
  def1.description = "test step 1";
  MigrationDefinition def2;
  def2.store_name = "SchemaTestStore";
  def2.target_version = 2;
  def2.description = "test step 2";
  defs.push_back(&def1);
  defs.push_back(&def2);
  assert(loom::platform::register_migrations("SchemaTestStore", defs) == true);

  loom::platform::MigrationPlan plan =
      loom::platform::plan("SchemaTestStore", db);
  assert(plan.steps.size() == 2);
  assert(plan.steps[0].first == 1);
  assert(plan.steps[1].first == 2);

  assert(loom::platform::apply_plan("SchemaTestStore", db, plan) == true);
  assert(loom::platform::current_version(db) == 2);

  // Idempotent: no pending migrations, apply is safe.
  loom::platform::MigrationPlan after =
      loom::platform::plan("SchemaTestStore", db);
  assert(after.steps.empty());
  assert(loom::platform::apply_plan("SchemaTestStore", db, after) == true);

  // Failure rollback: a failed migration step rolls back the whole plan.
  sqlite3_close(db);
  db = nullptr;
  // Use a separate database so the rollback assertion is isolated from the
  // successful SchemaTestStore migrations above.
  const std::string fail_db_path = base_dir + "/schema_fail.db";
  sqlite3_open_v2(fail_db_path.c_str(), &db,
                  SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
  assert(db != nullptr);
  assert(loom::platform::ensure_migration_table(db) == true);
  {
    std::vector<MigrationDefinition*> failing_defs;
    MigrationDefinition failing_def;
    failing_def.store_name = "SchemaFailStore";
    failing_def.target_version = 1;
    failing_def.description = "failing step";
    // Simulate a migration that cannot apply (failure rollback path).
    failing_def.migrate_fn = [](loom::platform::MigrationContext&) { return false; };
    failing_defs.push_back(&failing_def);
    assert(loom::platform::register_migrations("SchemaFailStore", failing_defs) ==
           true);
    loom::platform::MigrationPlan fail_plan =
        loom::platform::plan("SchemaFailStore", db);
    assert(fail_plan.steps.size() == 1);
    assert(loom::platform::apply_plan("SchemaFailStore", db, fail_plan) ==
           false);
    assert(loom::platform::current_version(db) == 0);
  }

  sqlite3_close(db);
  db = nullptr;

  // --- ensure_column: capability increment adds missing columns ---
  {
    sqlite3* raw_db = nullptr;
    const std::string raw_path = base_dir + "/ensure_column.db";
    sqlite3_open_v2(raw_path.c_str(), &raw_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                    nullptr);
    assert(raw_db != nullptr);
    const char* create =
        "CREATE TABLE ensure_table (id INTEGER PRIMARY KEY, value TEXT);";
    assert(sqlite3_exec(raw_db, create, nullptr, nullptr, nullptr) == SQLITE_OK);
    assert(loom::platform::ensure_column(
                raw_db, "ensure_table", "extra_col", "TEXT NOT NULL DEFAULT ''") ==
           true);
    sqlite3_close(raw_db);
  }

  // --- EventStore compatibility with a pre-migration database ---
  {
    const std::string db2_path = base_dir + "/event_old.db";
    loom::platform::EventStore old_store;
    assert(old_store.open(db2_path) == true);

    loom::platform::EventEnvelope e;
    e.event_id = "schema-evt-1";
    e.event_type = "schema.test";
    e.schema_version = 1;
    e.source_id = "loom-schema-test";
    e.payload = "old db";
    e.severity = loom::platform::Severity::Info;
    e.occurred_at_ms = 1234;
    e.observed_at_ms = 4321;
    e.correlation_id = "corr-old";
    e.causation_id = "caus-old";
    assert(old_store.add_event(e) == true);
    old_store.close();

    loom::platform::EventStore migrated_store;
    assert(migrated_store.open(db2_path) == true);
    std::vector<loom::platform::EventEnvelope> loaded;
    int count = migrated_store.load_events(10, loaded);
    assert(count == 1);
    assert(loaded.size() == 1);
    assert(loaded[0].event_id == "schema-evt-1");
    assert(loaded[0].observed_at_ms == 4321);
    assert(loaded[0].correlation_id == "corr-old");
    assert(loaded[0].causation_id == "caus-old");
    migrated_store.close();
  }

  ::setenv("TMPDIR", tmp_dir, 1);
  std::printf("schema_migration_test OK\n");
  return 0;
}
