#pragma once

#include <mutex>
#include <string>
#include <vector>

#include "loom/object/object.h"
#include "loom/platform/schema_migration.h"

struct sqlite3;

namespace loom::object {

// SQLite-backed object/resource store (docs/07): stable object ids, tags,
// Boxes (manual + rule), membership, search, scan error notes.
// Filesystem is authoritative; this store is a read-only index + membership.
class ObjectStore : public loom::platform::SchemaStore {
 public:
  ObjectStore() = default;
  ~ObjectStore();

  ObjectStore(const ObjectStore&) = delete;
  ObjectStore& operator=(const ObjectStore&) = delete;

  bool open(const std::string& path);
  void close();

  // Applies discovered objects (dedupe by identity: dev+ino; renames update
  // the path instead of creating a duplicate). Appends scan error notes.
  void apply_objects(std::vector<Object>& objects,
                     std::vector<ScanError>& errors,
                     std::vector<std::string>& notes);

  bool add_to_box(const std::string& box_id, const std::string& object_id,
                  const std::string& origin);
  bool remove_from_box(const std::string& box_id, const std::string& object_id);
  bool create_box(const std::string& box_id, const std::string& name,
                  const std::string& rule);

  // Manual membership (Box created without a rule).
  std::vector<std::string> manual_members(const std::string& box_id) const;

  // Rule-based collection view: boxes with rules evaluated over all objects.
  std::vector<std::string> rule_members(const std::string& box_id) const;

  std::vector<std::string> members(const std::string& box_id) const;

  // Search: substring over path/name/tag, or fnmatch over path.
  std::vector<std::string> search(const std::string& query) const;

  std::vector<std::string> tags_of(const std::string& object_id) const;

  std::vector<Object> load_all() const;
  bool get(const std::string& object_id, Object& out) const;

  // Load scan notes (e.g. permission denied, mount skipped).
  std::vector<ScanError> load_notes() const;

  // Next free box id suffix.
  std::string next_box_id() const;

  // ADR-004: schema migration hooks (capability increment only).
  const char* store_name() const { return "ObjectStore"; }
  int64_t schema_version() const { return 2; }
  bool migrate(loom::platform::MigrationContext& ctx);
  bool restore_backup(const std::string& backup_path);
  const std::string& db_path() const { return path_; }

 private:
  std::string path_;

  // Closes the database handle; caller must hold mutex_.
  void close_locked();

  sqlite3* db_ = nullptr;
  mutable std::mutex mutex_;
};

}  // namespace loom::object
