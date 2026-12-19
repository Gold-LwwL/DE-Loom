#include "loom/object/object_store.h"

#include <sqlite3.h>

#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "loom/object/object.h"

namespace loom::object {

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
    if (name != nullptr &&
        std::string(reinterpret_cast<const char*>(name)) == column) {
      found = true;
      break;
    }
  }
  sqlite3_finalize(stmt);
  return found;
}

void ensure_column(sqlite3* db, const char* table, const char* column,
                   const char* definition) {
  if (!column_exists(db, table, column)) {
    const std::string sql =
        std::string("ALTER TABLE ") + table + " ADD COLUMN " + column + " " +
        definition + ";";
    sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr);
  }
}

constexpr const char* kSchemaObjects =
    "CREATE TABLE IF NOT EXISTS loom_objects ("
    "object_id TEXT PRIMARY KEY,"
    "type INTEGER NOT NULL,"
    "source TEXT NOT NULL DEFAULT '',"
    "path TEXT NOT NULL DEFAULT '',"
    "dev INTEGER NOT NULL DEFAULT 0,"
    "ino INTEGER NOT NULL DEFAULT 0,"
    "size INTEGER NOT NULL DEFAULT 0,"
    "mtime_ms INTEGER NOT NULL DEFAULT 0,"
    "mode INTEGER NOT NULL DEFAULT 0,"
    "state TEXT NOT NULL DEFAULT 'ok',"
    "updated_at_ms INTEGER NOT NULL DEFAULT 0,"
    "symlink_target TEXT NOT NULL DEFAULT '',"
    "spatial_initialized INTEGER NOT NULL DEFAULT 0,"
    "position_x REAL NOT NULL DEFAULT 0,"
    "position_y REAL NOT NULL DEFAULT 0,"
    "position_z REAL NOT NULL DEFAULT 0,"
    "rotation_x REAL NOT NULL DEFAULT 0,"
    "rotation_y REAL NOT NULL DEFAULT 0,"
    "rotation_z REAL NOT NULL DEFAULT 0,"
    "scale_x REAL NOT NULL DEFAULT 1,"
    "scale_y REAL NOT NULL DEFAULT 1,"
    "scale_z REAL NOT NULL DEFAULT 1";

constexpr const char* kSchemaTags =
    "CREATE TABLE IF NOT EXISTS loom_tags ("
    "object_id TEXT NOT NULL,"
    "tag TEXT NOT NULL,"
    "PRIMARY KEY(object_id, tag)";

constexpr const char* kSchemaBoxes =
    "CREATE TABLE IF NOT EXISTS loom_boxes ("
    "box_id TEXT PRIMARY KEY,"
    "name TEXT NOT NULL DEFAULT '',"
    "rule TEXT NOT NULL DEFAULT ''";

constexpr const char* kSchemaMembers =
    "CREATE TABLE IF NOT EXISTS loom_box_members ("
    "box_id TEXT NOT NULL,"
    "object_id TEXT NOT NULL,"
    "origin TEXT NOT NULL DEFAULT 'manual',"
    "PRIMARY KEY(box_id, object_id)";

constexpr const char* kSchemaRelations =
    "CREATE TABLE IF NOT EXISTS loom_object_relations ("
    "from_object_id TEXT NOT NULL,"
    "to_object_id TEXT NOT NULL,"
    "relation TEXT NOT NULL DEFAULT '',"
    "origin TEXT NOT NULL DEFAULT '',"
    "created_at_ms INTEGER NOT NULL DEFAULT 0,"
    "PRIMARY KEY(from_object_id, to_object_id, relation)";

constexpr const char* kSchemaNotes =
    "CREATE TABLE IF NOT EXISTS loom_scan_notes ("
    "note_id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "path TEXT NOT NULL DEFAULT '',"
    "reason TEXT NOT NULL DEFAULT '',"
    "created_at_ms INTEGER NOT NULL DEFAULT 0";

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

const char* state_to_db(const ObjectState& state) {
  switch (state) {
    case ObjectState::Ok:
      return "ok";
    case ObjectState::Missing:
      return "missing";
    case ObjectState::Unreadable:
      return "unreadable";
    case ObjectState::Skipped:
      return "skipped";
  }
  return "ok";
}

bool db_state_to_enum(const char* text, ObjectState& out) {
  const std::string s(text);
  if (s == "ok") out = ObjectState::Ok;
  else if (s == "missing") out = ObjectState::Missing;
  else if (s == "unreadable") out = ObjectState::Unreadable;
  else if (s == "skipped") out = ObjectState::Skipped;
  return !s.empty();
}

bool fnmatch(const std::string& pattern, const std::string& text, bool) {
  // Simple glob matcher: * any sequence, ? any single char.
  size_t p = 0, t = 0;
  while (p < pattern.size() || t < text.size()) {
    if (p < pattern.size() && (pattern[p] == '*' || pattern[p] == '?')) {
      if (pattern[p] == '*') {
        // Find the first literal after the star.
        const size_t star_end =
            pattern.find_first_of("?*", p + 1);
        if (star_end == std::string::npos) {
          // Star consumes everything; the remaining pattern must match a
          // suffix of the text (i.e. appear at the end).
          const std::string rest = pattern.substr(p + 1);
          if (rest.empty()) {
            return true;
          }
          const size_t pos = text.find(rest);
          return pos != std::string::npos &&
                 pos + rest.size() == text.size();
        }
        for (size_t i = p + 1; i < star_end; ++i) {
          if (pattern[i] != '?' && pattern[i] != '*') {
            return false;
          }
        }
        size_t s = star_end;
        while (s <= t) {
          size_t k = text.find(pattern.substr(star_end), s);
          if (k == std::string::npos) {
            return false;
          }
          s = k + pattern.substr(star_end).size();
        }
        p = star_end + 1;
        t += 1;
      } else {
        if (t < text.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
          ++p;
          ++t;
        } else {
          return false;
        }
      }
    } else if (t < text.size() && (pattern[p] == text[t])) {
      ++p;
      ++t;
    } else {
      return false;
    }
  }
  return p == pattern.size();
}

bool matches_rule(const Object& obj, const std::string& rule) {
  // Split into "field=value" tokens on ';' or '|'.
  std::vector<std::pair<std::string, std::string>> parsed;
  std::string current;
  auto flush = [&]() -> bool {
    if (current.empty()) {
      return true;
    }
    const size_t eq = current.find('=');
    if (eq == std::string::npos) {
      return false;
    }
    parsed.emplace_back(current.substr(0, eq), current.substr(eq + 1));
    current.clear();
    return true;
  };
  for (char c : rule) {
    if (c == ';' || c == '|') {
      if (!flush()) {
        return false;
      }
    } else {
      current += c;
    }
  }
  if (!flush()) {
    return false;
  }

  for (const auto& [field, value] : parsed) {
    if (field == "type") {
      if (to_string(obj.type) != value) return false;
    } else if (field == "tag") {
      bool found = false;
      for (const auto& tag : obj.tags) {
        if (tag == value) {
          found = true;
          break;
        }
      }
      if (!found) return false;
    } else if (field == "path") {
      if (!fnmatch(value, obj.path, false)) return false;
    } else {
      return false;
    }
  }
  return true;
}

}  // namespace

ObjectStore::~ObjectStore() { close(); }

bool ObjectStore::open(const std::string& path) {
  // Prepare the new database handle outside the mutex; SQLite internal
  // locking can interact badly with std::mutex on some glibc/kernel combos.
  sqlite3* new_db = nullptr;
  int rc = sqlite3_open_v2(path.c_str(), &new_db,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                            nullptr);
  if (rc != SQLITE_OK) {
    std::fprintf(stderr, "loom-object: cannot open %s: %s\n", path.c_str(),
                 sqlite3_errmsg(new_db));
    sqlite3_close(new_db);
    return false;
  }
  sqlite3_busy_timeout(new_db, 2000);
  const std::string schema =
      std::string(kSchemaObjects) + ");\n" + kSchemaTags + ");\n" +
      kSchemaBoxes + ");\n" + kSchemaMembers + ");\n" +
      kSchemaRelations + ");\n" + kSchemaNotes + ");";
  if (sqlite3_exec(new_db, schema.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK) {
    std::fprintf(stderr, "loom-object: schema create failed: %s\n",
                 sqlite3_errmsg(new_db));
    sqlite3_close(new_db);
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  close_locked();
  db_ = new_db;
  path_ = path;
  // ADR-004 version guard: register migration definitions and migrate up to
  // the current schema version on open (capability increment only).
  {
    loom::platform::MigrationDefinition def;
    def.store_name = "ObjectStore";
    def.target_version = 3;
    def.description =
        "object store schema capability (objects/tags/boxes/members/relations/spatial)";
    def.migrate_fn = [](loom::platform::MigrationContext& ctx) {
      loom::platform::ensure_column(ctx.db, "loom_objects", "notes",
                                    "TEXT NOT NULL DEFAULT ''");
      loom::platform::ensure_column(ctx.db, "loom_objects", "spatial_initialized",
                                    "INTEGER NOT NULL DEFAULT 0");
      loom::platform::ensure_column(ctx.db, "loom_objects", "position_x",
                                    "REAL NOT NULL DEFAULT 0");
      loom::platform::ensure_column(ctx.db, "loom_objects", "position_y",
                                    "REAL NOT NULL DEFAULT 0");
      loom::platform::ensure_column(ctx.db, "loom_objects", "position_z",
                                    "REAL NOT NULL DEFAULT 0");
      loom::platform::ensure_column(ctx.db, "loom_objects", "rotation_x",
                                    "REAL NOT NULL DEFAULT 0");
      loom::platform::ensure_column(ctx.db, "loom_objects", "rotation_y",
                                    "REAL NOT NULL DEFAULT 0");
      loom::platform::ensure_column(ctx.db, "loom_objects", "rotation_z",
                                    "REAL NOT NULL DEFAULT 0");
      loom::platform::ensure_column(ctx.db, "loom_objects", "scale_x",
                                    "REAL NOT NULL DEFAULT 1");
      loom::platform::ensure_column(ctx.db, "loom_objects", "scale_y",
                                    "REAL NOT NULL DEFAULT 1");
      loom::platform::ensure_column(ctx.db, "loom_objects", "scale_z",
                                    "REAL NOT NULL DEFAULT 1");
      return true;
    };
    std::vector<loom::platform::MigrationDefinition*> defs;
    defs.push_back(&def);
    loom::platform::register_migrations("ObjectStore", defs);
    loom::platform::register_store("ObjectStore", *this);
  }
  loom::platform::ensure_schema_migrated("ObjectStore", new_db);
  return true;
}

void ObjectStore::close_locked() {
  if (db_ != nullptr) {
    sqlite3_close(db_);
    db_ = nullptr;
  }
}

void ObjectStore::close() {
  std::lock_guard<std::mutex> lock(mutex_);
  close_locked();
}

void ObjectStore::apply_objects(std::vector<Object>& objects,
                                std::vector<ScanError>& errors,
                                std::vector<std::string>& notes) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return;
  }
  // Load existing identities (dev, ino).
  std::map<ObjectIdentity, Object> by_identity;
  sqlite3_stmt* lookup = nullptr;
  const char* lookup_sql = "SELECT object_id, path, dev, ino FROM loom_objects;";
  if (sqlite3_prepare_v2(db_, lookup_sql, -1, &lookup, nullptr) == SQLITE_OK) {
    while (sqlite3_step(lookup) == SQLITE_ROW) {
      Object existing;
      existing.object_id = reinterpret_cast<const char*>(
          sqlite3_column_text(lookup, 0));
      existing.path = reinterpret_cast<const char*>(sqlite3_column_text(lookup, 1));
      existing.identity.dev = sqlite3_column_int64(lookup, 2);
      existing.identity.ino = sqlite3_column_int64(lookup, 3);
      by_identity.emplace(existing.identity, existing);
    }
    sqlite3_finalize(lookup);
  }

  for (const auto& obj : objects) {
    const auto it = by_identity.find(obj.identity);
    if (it != by_identity.end()) {
      // Existing identity: update metadata; preserve id (rename association).
      if (it->second.path != obj.path) {
        notes.push_back("rename: " + it->second.path + " -> " + obj.path);
      }
      it->second.path = obj.path;
      it->second.type = obj.type;
      it->second.state = obj.state;
      it->second.size = obj.size;
      it->second.mtime_ms = obj.mtime_ms;
      it->second.mode = obj.mode;
      it->second.symlink_target = obj.symlink_target;
      it->second.tags = obj.tags;
      sqlite3_stmt* upd = nullptr;
      const char* sql =
          "UPDATE loom_objects SET path=?, type=?, state=?, size=?, mtime_ms=?, "
          "mode=?, symlink_target=?, updated_at_ms=? WHERE object_id=?;";
      if (sqlite3_prepare_v2(db_, sql, -1, &upd, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(upd, 1, obj.path.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(upd, 2, static_cast<int>(obj.type));
        sqlite3_bind_text(upd, 3, state_to_db(obj.state), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(upd, 4, obj.size);
        sqlite3_bind_int(upd, 5, obj.mtime_ms);
        sqlite3_bind_int(upd, 6, obj.mode);
        sqlite3_bind_text(upd, 7, obj.symlink_target.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(upd, 8, now_ms());
        sqlite3_bind_text(upd, 9, it->second.object_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(upd);
        sqlite3_finalize(upd);
      }
    } else {
      sqlite3_stmt* ins = nullptr;
      const char* sql =
          "INSERT INTO loom_objects (object_id, type, source, path, dev, ino, "
          "size, mtime_ms, mode, state, updated_at_ms, symlink_target, "
          "spatial_initialized, position_x, position_y, position_z, "
          "rotation_x, rotation_y, rotation_z, scale_x, scale_y, scale_z) "
          "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, "
          "?13, ?14, ?15, ?16, ?17, ?18, ?19, ?20, ?21, ?22);";
      if (sqlite3_prepare_v2(db_, sql, -1, &ins, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(ins, 1, obj.object_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins, 2, static_cast<int>(obj.type));
        sqlite3_bind_text(ins, 3, obj.source.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 4, obj.path.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins, 5, static_cast<int>(obj.identity.dev));
        sqlite3_bind_int(ins, 6, static_cast<int>(obj.identity.ino));
        sqlite3_bind_int(ins, 7, obj.size);
        sqlite3_bind_int(ins, 8, obj.mtime_ms);
        sqlite3_bind_int(ins, 9, obj.mode);
        sqlite3_bind_text(ins, 10, state_to_db(obj.state), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins, 11, now_ms());
        sqlite3_bind_text(ins, 12, obj.symlink_target.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(ins, 13, obj.spatial_initialized ? 1 : 0);
        sqlite3_bind_double(ins, 14, obj.position[0]);
        sqlite3_bind_double(ins, 15, obj.position[1]);
        sqlite3_bind_double(ins, 16, obj.position[2]);
        sqlite3_bind_double(ins, 17, obj.rotation[0]);
        sqlite3_bind_double(ins, 18, obj.rotation[1]);
        sqlite3_bind_double(ins, 19, obj.rotation[2]);
        sqlite3_bind_double(ins, 20, obj.scale[0]);
        sqlite3_bind_double(ins, 21, obj.scale[1]);
        sqlite3_bind_double(ins, 22, obj.scale[2]);
        sqlite3_step(ins);
        sqlite3_finalize(ins);
      }
    }
    for (const auto& tag : obj.tags) {
      sqlite3_stmt* tstmt = nullptr;
      const char* sql =
          "INSERT OR IGNORE INTO loom_tags (object_id, tag) VALUES (?1, ?2);";
      if (sqlite3_prepare_v2(db_, sql, -1, &tstmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(tstmt, 1, obj.object_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(tstmt, 2, tag.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(tstmt);
        sqlite3_finalize(tstmt);
      }
    }
  }
  errors.clear();
}

bool ObjectStore::add_to_box(const std::string& box_id,
                             const std::string& object_id,
                             const std::string& origin) {
  std::lock_guard<std::mutex> lock(mutex_);
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "INSERT OR IGNORE INTO loom_box_members (box_id, object_id, origin) "
      "VALUES (?1, ?2, ?3);";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_text(stmt, 1, box_id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 2, object_id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 3, origin.c_str(), -1, SQLITE_TRANSIENT);
  const int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  return rc == SQLITE_DONE;
}

bool ObjectStore::remove_from_box(const std::string& box_id,
                                  const std::string& object_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "DELETE FROM loom_box_members WHERE box_id=?1 AND object_id=?2;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_text(stmt, 1, box_id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 2, object_id.c_str(), -1, SQLITE_TRANSIENT);
  const int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  return rc == SQLITE_DONE;
}

bool ObjectStore::create_box(const std::string& box_id, const std::string& name,
                             const std::string& rule) {
  std::lock_guard<std::mutex> lock(mutex_);
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "INSERT OR IGNORE INTO loom_boxes (box_id, name, rule) VALUES (?1, ?2, ?3);";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_text(stmt, 1, box_id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 2, name.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 3, rule.c_str(), -1, SQLITE_TRANSIENT);
  const int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  return rc == SQLITE_DONE;
}

std::vector<std::string> ObjectStore::manual_members(const std::string& box_id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::string> ids;
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "SELECT object_id FROM loom_box_members WHERE box_id=?1 "
                    "AND origin='manual' ORDER BY rowid;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return ids;
  }
  sqlite3_bind_text(stmt, 1, box_id.c_str(), -1, SQLITE_TRANSIENT);
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    ids.push_back(reinterpret_cast<const char*>(
        sqlite3_column_text(stmt, 0)));
  }
  sqlite3_finalize(stmt);
  return ids;
}

std::vector<std::string> ObjectStore::rule_members(const std::string& box_id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::string> ids;
  if (db_ == nullptr) {
    return ids;
  }

  // Read the Box rule.
  std::string rule;
  sqlite3_stmt* box_stmt = nullptr;
  const char* box_sql = "SELECT rule FROM loom_boxes WHERE box_id=?1;";
  if (sqlite3_prepare_v2(db_, box_sql, -1, &box_stmt, nullptr) != SQLITE_OK) {
    return ids;
  }
  sqlite3_bind_text(box_stmt, 1, box_id.c_str(), -1, SQLITE_TRANSIENT);
  if (sqlite3_step(box_stmt) == SQLITE_ROW && sqlite3_column_text(box_stmt, 0)) {
    rule = reinterpret_cast<const char*>(sqlite3_column_text(box_stmt, 0));
  }
  sqlite3_finalize(box_stmt);
  if (rule.empty()) {
    return ids;
  }

  // Evaluate the rule over all objects (rule-based view, no materialization).
  sqlite3_stmt* obj_stmt = nullptr;
  const char* obj_sql = "SELECT object_id, type, path FROM loom_objects;";
  if (sqlite3_prepare_v2(db_, obj_sql, -1, &obj_stmt, nullptr) != SQLITE_OK) {
    return ids;
  }
  while (sqlite3_step(obj_stmt) == SQLITE_ROW) {
    Object obj;
    obj.object_id = reinterpret_cast<const char*>(
        sqlite3_column_text(obj_stmt, 0));
    type_from_id(sqlite3_column_int(obj_stmt, 1), obj.type);
    obj.path = reinterpret_cast<const char*>(sqlite3_column_text(obj_stmt, 2));

    // Tags for this object.
    sqlite3_stmt* tag_stmt = nullptr;
    const char* tag_sql =
        "SELECT tag FROM loom_tags WHERE object_id=?1;";
    if (sqlite3_prepare_v2(db_, tag_sql, -1, &tag_stmt, nullptr) == SQLITE_OK) {
      sqlite3_bind_text(tag_stmt, 1, obj.object_id.c_str(), -1, SQLITE_TRANSIENT);
      while (sqlite3_step(tag_stmt) == SQLITE_ROW) {
        obj.tags.push_back(reinterpret_cast<const char*>(
            sqlite3_column_text(tag_stmt, 0)));
      }
      sqlite3_finalize(tag_stmt);
    }

    const bool matched = matches_rule(obj, rule);
    if (matched) {
      ids.push_back(obj.object_id);
    }
  }
  sqlite3_finalize(obj_stmt);
  return ids;
}

std::vector<std::string> ObjectStore::members(const std::string& box_id) const {
  // manual_members()/rule_members() lock the mutex themselves; do not lock
  // here to avoid recursive locking of a non-recursive std::mutex.
  std::vector<std::string> ids = manual_members(box_id);
  for (const auto& id : rule_members(box_id)) {
    bool exists = false;
    for (const auto& m : ids) {
      if (m == id) {
        exists = true;
        break;
      }
    }
    if (!exists) {
      ids.push_back(id);
    }
  }
  return ids;
}

std::vector<std::string> ObjectStore::search(const std::string& query) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::string> ids;
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT DISTINCT object_id FROM loom_objects WHERE lower(path) LIKE "
      "'%' || lower(?) || '%' "
      "OR EXISTS(SELECT 1 FROM loom_tags WHERE loom_tags.object_id = "
      "loom_objects.object_id AND lower(loom_tags.tag) LIKE "
      "'%' || lower(?) || '%');";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
    sqlite3_bind_text(stmt, 1, query.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, query.c_str(), -1, SQLITE_TRANSIENT);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
      ids.push_back(reinterpret_cast<const char*>(
          sqlite3_column_text(stmt, 0)));
    }
    sqlite3_finalize(stmt);
  }
  return ids;
}

std::vector<std::string> ObjectStore::tags_of(const std::string& object_id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::string> tags;
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT tag FROM loom_tags WHERE object_id=?1 ORDER BY rowid;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return tags;
  }
  sqlite3_bind_text(stmt, 1, object_id.c_str(), -1, SQLITE_TRANSIENT);
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    tags.push_back(reinterpret_cast<const char*>(
        sqlite3_column_text(stmt, 0)));
  }
  sqlite3_finalize(stmt);
  return tags;
}

std::vector<Object> ObjectStore::load_all() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<Object> objects;
  if (db_ == nullptr) {
    return objects;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT object_id, type, source, path, dev, ino, size, mtime_ms, mode, "
      "state, updated_at_ms, symlink_target, spatial_initialized, "
      "position_x, position_y, position_z, rotation_x, rotation_y, rotation_z, "
      "scale_x, scale_y, scale_z FROM loom_objects ORDER BY rowid;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
    while (sqlite3_step(stmt) == SQLITE_ROW) {
      Object obj;
      obj.object_id = reinterpret_cast<const char*>(
          sqlite3_column_text(stmt, 0));
      const int type = sqlite3_column_int(stmt, 1);
      type_from_id(type, obj.type);
      obj.source = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
      obj.path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
      obj.identity.dev = sqlite3_column_int64(stmt, 4);
      obj.identity.ino = sqlite3_column_int64(stmt, 5);
      obj.size = sqlite3_column_int64(stmt, 6);
      obj.mtime_ms = sqlite3_column_int64(stmt, 7);
      obj.mode = sqlite3_column_int(stmt, 8);
      ObjectState state = ObjectState::Ok;
      db_state_to_enum(
          reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9)),
          state);
      obj.state = state;
      obj.updated_at_ms = sqlite3_column_int64(stmt, 10);
      obj.symlink_target = reinterpret_cast<const char*>(
          sqlite3_column_text(stmt, 11));
      obj.spatial_initialized = sqlite3_column_int(stmt, 12) != 0;
      obj.position[0] = sqlite3_column_double(stmt, 13);
      obj.position[1] = sqlite3_column_double(stmt, 14);
      obj.position[2] = sqlite3_column_double(stmt, 15);
      obj.rotation[0] = sqlite3_column_double(stmt, 16);
      obj.rotation[1] = sqlite3_column_double(stmt, 17);
      obj.rotation[2] = sqlite3_column_double(stmt, 18);
      obj.scale[0] = sqlite3_column_double(stmt, 19);
      obj.scale[1] = sqlite3_column_double(stmt, 20);
      obj.scale[2] = sqlite3_column_double(stmt, 21);
      objects.push_back(std::move(obj));
    }
  }
  sqlite3_finalize(stmt);
  return objects;
}

bool ObjectStore::get(const std::string& object_id, Object& out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT object_id, type, source, path, dev, ino, size, mtime_ms, mode, "
      "state, updated_at_ms, symlink_target, spatial_initialized, "
      "position_x, position_y, position_z, rotation_x, rotation_y, rotation_z, "
      "scale_x, scale_y, scale_z FROM loom_objects WHERE object_id=?1;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_text(stmt, 1, object_id.c_str(), -1, SQLITE_TRANSIENT);
  bool found = false;
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    Object obj;
    obj.object_id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
    type_from_id(sqlite3_column_int(stmt, 1), obj.type);
    obj.source = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
    obj.path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
    obj.identity.dev = sqlite3_column_int64(stmt, 4);
    obj.identity.ino = sqlite3_column_int64(stmt, 5);
    obj.size = sqlite3_column_int64(stmt, 6);
    obj.mtime_ms = sqlite3_column_int64(stmt, 7);
    obj.mode = sqlite3_column_int(stmt, 8);
    ObjectState state = ObjectState::Ok;
    db_state_to_enum(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9)),
                     state);
    obj.state = state;
    obj.updated_at_ms = sqlite3_column_int64(stmt, 10);
    obj.symlink_target = reinterpret_cast<const char*>(
        sqlite3_column_text(stmt, 11));
    obj.spatial_initialized = sqlite3_column_int(stmt, 12) != 0;
    obj.position[0] = sqlite3_column_double(stmt, 13);
    obj.position[1] = sqlite3_column_double(stmt, 14);
    obj.position[2] = sqlite3_column_double(stmt, 15);
    obj.rotation[0] = sqlite3_column_double(stmt, 16);
    obj.rotation[1] = sqlite3_column_double(stmt, 17);
    obj.rotation[2] = sqlite3_column_double(stmt, 18);
    obj.scale[0] = sqlite3_column_double(stmt, 19);
    obj.scale[1] = sqlite3_column_double(stmt, 20);
    obj.scale[2] = sqlite3_column_double(stmt, 21);
    out = std::move(obj);
    found = true;
  }
  sqlite3_finalize(stmt);
  return found;
}

bool ObjectStore::set_spatial_transform(const std::string& object_id,
                                       double x, double y, double z,
                                       double rx, double ry, double rz,
                                       double sx, double sy, double sz) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "UPDATE loom_objects SET spatial_initialized=1, position_x=?1, "
      "position_y=?2, position_z=?3, rotation_x=?4, rotation_y=?5, "
      "rotation_z=?6, scale_x=?7, scale_y=?8, scale_z=?9, updated_at_ms=?10 "
      "WHERE object_id=?11;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_double(stmt, 1, x);
  sqlite3_bind_double(stmt, 2, y);
  sqlite3_bind_double(stmt, 3, z);
  sqlite3_bind_double(stmt, 4, rx);
  sqlite3_bind_double(stmt, 5, ry);
  sqlite3_bind_double(stmt, 6, rz);
  sqlite3_bind_double(stmt, 7, sx);
  sqlite3_bind_double(stmt, 8, sy);
  sqlite3_bind_double(stmt, 9, sz);
  sqlite3_bind_int64(stmt, 10, now_ms());
  sqlite3_bind_text(stmt, 11, object_id.c_str(), -1, SQLITE_TRANSIENT);
  const int rc = sqlite3_step(stmt);
  const int changed = sqlite3_changes(db_);
  sqlite3_finalize(stmt);
  return rc == SQLITE_DONE && changed == 1;
}

bool ObjectStore::get_spatial_transform(const std::string& object_id,
                                       double& x, double& y, double& z,
                                       double& rx, double& ry, double& rz,
                                       double& sx, double& sy,
                                       double& sz) const {
  Object obj;
  if (!get(object_id, obj) || !obj.spatial_initialized) {
    return false;
  }
  x = obj.position[0];
  y = obj.position[1];
  z = obj.position[2];
  rx = obj.rotation[0];
  ry = obj.rotation[1];
  rz = obj.rotation[2];
  sx = obj.scale[0];
  sy = obj.scale[1];
  sz = obj.scale[2];
  return true;
}

bool ObjectStore::add_relation(const std::string& from_object_id,
                               const std::string& to_object_id,
                               const std::string& relation,
                               const std::string& origin) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr || from_object_id.empty() || to_object_id.empty()) {
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "INSERT OR REPLACE INTO loom_object_relations "
      "(from_object_id, to_object_id, relation, origin, created_at_ms) "
      "VALUES (?1, ?2, ?3, ?4, ?5);";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_text(stmt, 1, from_object_id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 2, to_object_id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 3, relation.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 4, origin.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(stmt, 5, now_ms());
  const int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  return rc == SQLITE_DONE;
}

bool ObjectStore::remove_relation(const std::string& from_object_id,
                                  const std::string& to_object_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "DELETE FROM loom_object_relations WHERE from_object_id=?1 AND "
      "to_object_id=?2;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return false;
  }
  sqlite3_bind_text(stmt, 1, from_object_id.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 2, to_object_id.c_str(), -1, SQLITE_TRANSIENT);
  const int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  return rc == SQLITE_DONE;
}

std::vector<ObjectStore::ObjectRelation> ObjectStore::relations_of(
    const std::string& object_id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<ObjectRelation> relations;
  if (db_ == nullptr) {
    return relations;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT from_object_id, to_object_id, relation, origin, created_at_ms "
      "FROM loom_object_relations WHERE from_object_id=?1 OR to_object_id=?1 "
      "ORDER BY rowid;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return relations;
  }
  sqlite3_bind_text(stmt, 1, object_id.c_str(), -1, SQLITE_TRANSIENT);
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    ObjectRelation relation;
    relation.from_object_id = reinterpret_cast<const char*>(
        sqlite3_column_text(stmt, 0));
    relation.to_object_id = reinterpret_cast<const char*>(
        sqlite3_column_text(stmt, 1));
    relation.relation = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
    relation.origin = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
    relation.created_at_ms = sqlite3_column_int64(stmt, 4);
    relations.push_back(std::move(relation));
  }
  sqlite3_finalize(stmt);
  return relations;
}

std::vector<ObjectStore::ObjectRelation> ObjectStore::load_relations() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<ObjectRelation> relations;
  if (db_ == nullptr) {
    return relations;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT from_object_id, to_object_id, relation, origin, created_at_ms "
      "FROM loom_object_relations ORDER BY rowid;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return relations;
  }
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    ObjectRelation relation;
    relation.from_object_id = reinterpret_cast<const char*>(
        sqlite3_column_text(stmt, 0));
    relation.to_object_id = reinterpret_cast<const char*>(
        sqlite3_column_text(stmt, 1));
    relation.relation = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
    relation.origin = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
    relation.created_at_ms = sqlite3_column_int64(stmt, 4);
    relations.push_back(std::move(relation));
  }
  sqlite3_finalize(stmt);
  return relations;
}

std::vector<ScanError> ObjectStore::load_notes() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<ScanError> notes;
  if (db_ == nullptr) {
    return notes;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "SELECT path, reason, errnum FROM loom_scan_notes ORDER BY rowid;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    return notes;
  }
  while (sqlite3_step(stmt) == SQLITE_ROW) {
    ScanError e;
    e.path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
    e.reason = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
    e.errnum = sqlite3_column_int(stmt, 2);
    notes.push_back(e);
  }
  sqlite3_finalize(stmt);
  return notes;
}

std::string ObjectStore::next_box_id() const {
  std::lock_guard<std::mutex> lock(mutex_);
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "SELECT COUNT(*) FROM loom_boxes;";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
    sqlite3_step(stmt);
    unsigned long n = sqlite3_column_int64(stmt, 0);
    sqlite3_finalize(stmt);
    return "box-" + std::to_string(n + 1);
  }
  return "box-1";
}

bool ObjectStore::migrate(loom::platform::MigrationContext& ctx) {
  (void)ctx;
  std::lock_guard<std::mutex> lock(mutex_);
  if (db_ == nullptr) {
    return false;
  }
  // ADR-004 capability increment: ensure the object schema fields exist. This
  // is idempotent and preserves existing rows.
  ensure_column(db_, "loom_objects", "notes", "TEXT NOT NULL DEFAULT ''");
  ensure_column(db_, "loom_objects", "spatial_initialized",
                "INTEGER NOT NULL DEFAULT 0");
  ensure_column(db_, "loom_objects", "position_x", "REAL NOT NULL DEFAULT 0");
  ensure_column(db_, "loom_objects", "position_y", "REAL NOT NULL DEFAULT 0");
  ensure_column(db_, "loom_objects", "position_z", "REAL NOT NULL DEFAULT 0");
  ensure_column(db_, "loom_objects", "rotation_x", "REAL NOT NULL DEFAULT 0");
  ensure_column(db_, "loom_objects", "rotation_y", "REAL NOT NULL DEFAULT 0");
  ensure_column(db_, "loom_objects", "rotation_z", "REAL NOT NULL DEFAULT 0");
  ensure_column(db_, "loom_objects", "scale_x", "REAL NOT NULL DEFAULT 1");
  ensure_column(db_, "loom_objects", "scale_y", "REAL NOT NULL DEFAULT 1");
  ensure_column(db_, "loom_objects", "scale_z", "REAL NOT NULL DEFAULT 1");
  const std::string relations_schema = std::string(kSchemaRelations) + ");";
  sqlite3_exec(db_, relations_schema.c_str(), nullptr, nullptr, nullptr);
  return true;
}

bool ObjectStore::restore_backup(const std::string& backup_path) {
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

}  // namespace loom::object
