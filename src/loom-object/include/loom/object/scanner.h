#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <sys/stat.h>

#include "loom/object/object.h"

namespace loom::object {

// Filesystem discovery options (docs/07): read-only walk.
struct ScanOptions {
  bool follow_symlinks = false;   // never follow by default (loop safety)
  bool include_hidden = false;
  bool cross_filesystems = false;  // do not cross mount points by default
  int max_entries = 200000;        // safety bound
};

struct ScanReport {
  std::vector<Object> objects;
  std::vector<ScanError> errors;   // permission denied, network fs skipped
  std::vector<std::string> notes;  // informational
  int scanned_dirs = 0;
};

// Discovers objects under a root path. Never modifies the filesystem.
// - Permission errors are recorded (visible), not silently skipped.
// - Symbolic links are recorded but not followed by default.
// - Mount point boundaries are respected unless cross_filesystems is true.
// - Network filesystems (NFS/CIFS/FUSE) are skipped and reported.
class Scanner {
 public:
  explicit Scanner(ScanOptions options = {});

  ScanReport scan(const std::string& root, const std::string& source);

 private:
  void walk(const std::string& path, const std::string& source,
            ScanReport& report, int depth);
  void consider(const std::string& path, const struct ::stat& info,
                const std::string& source, ScanReport& report, int depth,
                bool is_link);

  ScanOptions options_;
};

}  // namespace loom::object