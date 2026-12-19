#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace loom::object {

// Object type system (docs/07): files, directories, apps, devices, tasks,
// documents, models, datasets.
enum class ObjectType {
  File,
  Directory,
  Symlink,
  Application,
  Device,
  Task,
  Document,
  Model,
  Dataset,
  Unknown,
};

const char* to_string(ObjectType type);
bool from_string(const std::string& text, ObjectType& out);

// Object type <-> stored integer value.
int type_id(ObjectType type);
bool type_from_id(int id, ObjectType& out);

// Object state for discovery/diagnostics.
enum class ObjectState { Ok, Missing, Unreadable, Skipped };

const char* to_string(ObjectState state);

// Stable object identity: derived from filesystem identity (device + inode),
// so a rename preserves the object id as long as the file stays on the same
// filesystem (docs/07: paths can change; path alone is not a permanent id).
struct ObjectIdentity {
  uint64_t dev = 0;
  uint64_t ino = 0;

  bool operator<(const ObjectIdentity& other) const {
    if (dev != other.dev) return dev < other.dev;
    return ino < other.ino;
  }
  bool operator==(const ObjectIdentity& other) const {
    return dev == other.dev && ino == other.ino;
  }
};

std::string make_object_id(const ObjectIdentity& identity);

// One discovered object (source of truth is the filesystem; metadata is a
// read-only index; nothing here rewrites the source).
struct Object {
  std::string object_id;
  ObjectType type = ObjectType::Unknown;
  std::string source;  // e.g. "fs:/home/user/project"
  std::string path;
  ObjectIdentity identity;
  int64_t size = 0;
  int64_t mtime_ms = 0;
  uint32_t mode = 0;
  std::string symlink_target;
  ObjectState state = ObjectState::Ok;
  std::vector<std::string> tags;
  int64_t updated_at_ms = 0;

  // Spatial expression is persisted separately from filesystem identity.
  bool spatial_initialized = false;
  double position[3] = {0.0, 0.0, 0.0};
  double rotation[3] = {0.0, 0.0, 0.0};
  double scale[3] = {1.0, 1.0, 1.0};
};

// A scan/diagnostic problem, visible to the user (docs/07: scan errors must
// be visible; permission denied is reported, not silently skipped).
struct ScanError {
  std::string path;
  std::string reason;  // e.g. "permission denied", "network filesystem skipped"
  int errnum = 0;
};

// Box: virtual collection; membership never moves/copies/renames files.
struct Box {
  std::string box_id;
  std::string name;
  // Empty rule = manual Box; otherwise rule-based membership (evaluated).
  std::string rule;
};

}  // namespace loom::object