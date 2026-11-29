#include "loom/editor/safe_writer.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <sys/stat.h>

namespace loom::editor {

namespace {

std::string temp_path(const std::string& path) {
  return path + ".tmp";
}

}  // namespace

bool safe_write(const std::string& path, const std::string& content) {
  const std::string tmp = temp_path(path);
  FILE* f = std::fopen(tmp.c_str(), "w");
  if (!f) {
    return false;
  }
  const bool write_ok = std::fwrite(content.data(), 1, content.size(), f) ==
                        content.size();
  std::fclose(f);
  if (!write_ok) {
    std::remove(tmp.c_str());
    return false;
  }
  // Carry over target permissions if it exists.
  struct stat st;
  if (::stat(path.c_str(), &st) == 0) {
    ::chmod(tmp.c_str(), st.st_mode);
  }
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    std::remove(tmp.c_str());
    return false;
  }
  return true;
}

}  // namespace loom::editor