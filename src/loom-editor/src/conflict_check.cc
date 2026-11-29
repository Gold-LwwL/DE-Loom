#include "loom/editor/conflict_check.h"

#include <sys/stat.h>

namespace loom::editor {

namespace {

std::string file_mtime(const std::string& path) {
  struct stat st;
  if (::stat(path.c_str(), &st) != 0) {
    return {};
  }
  return std::to_string(st.st_mtime);
}

}  // namespace

ConflictResult detect_conflict(const FileProbe& baseline,
                               const std::string& current_path,
                               const std::string& current_hash,
                               const std::string& current_mtime) {
  ConflictResult result;
  if (baseline.mtime != current_mtime) {
    result.conflict = true;
    result.reason = "file mtime changed";
  }
  if (baseline.content_hash != current_hash) {
    result.conflict = true;
    result.reason = "content hash changed";
  }
  return result;
}

}  // namespace loom::editor