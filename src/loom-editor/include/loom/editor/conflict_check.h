#pragma once

#include <string>
#include <vector>

#include "loom/editor/parser_adapter.h"

namespace loom::editor {

// Detects external modifications using mtime + content hash (docs/06 §3).
struct FileProbe {
  std::string path;
  std::string content_hash;   // sha1-like hash placeholder for validation
  std::string mtime;
};

// Conflict detection result.
struct ConflictResult {
  bool conflict = false;
  std::string reason;
};

// Compares a previously recorded probe with current file state.
// Returns conflict=true if mtime changed and content hash differs.
ConflictResult detect_conflict(const FileProbe& baseline,
                               const std::string& current_path,
                               const std::string& current_hash,
                               const std::string& current_mtime);

}  // namespace loom::editor