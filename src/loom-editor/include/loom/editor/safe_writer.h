#pragma once

#include <string>

namespace loom::editor {

// Safe write-back (docs/06 §4): writes via a temporary file in the same
// directory, then atomically renames over the target. The original file is
// preserved on failure. Permissions of the target are carried over.
bool safe_write(const std::string& path, const std::string& content);

}  // namespace loom::editor
