#include "loom/desktop/config.h"

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace loom::desktop {

namespace {

std::string home_dir() {
  const char* home = std::getenv("HOME");
  return home != nullptr && home[0] != '\0' ? std::string(home) : std::string("~");
}

std::string expand_tilde(const std::string& path) {
  if (path.rfind("~", 0) == 0) {
    return home_dir() + path.substr(1);
  }
  return path;
}

}  // namespace

ConfigLoader::ConfigLoader(const std::string& path_override)
    : path_(path_override.empty() ? std::string("") : path_override) {}

bool ConfigLoader::load() {
  if (path_.empty()) {
    const std::string default_path =
        std::string("~/.loom/config");
    path_ = default_path;
  }
  path_ = expand_tilde(path_);

  // Read the config file if it exists; a missing file uses defaults only.
  std::ifstream in(path_);
  if (in.is_open()) {
    std::string line;
    while (std::getline(in, line)) {
      const std::size_t eq = line.find('=');
      if (eq == std::string::npos) {
        continue;
      }
      const std::string key = line.substr(0, eq);
      const std::string value = line.substr(eq + 1);
      if (key == "display_name") {
        cfg_.display_name = value;
      } else if (key == "log_dir") {
        cfg_.log_dir = value;
      } else if (key == "log_level") {
        cfg_.log_level = value;
      }
    }
  }

  // Environment overrides always take precedence (even when the config file
  // is absent or has defaults).
  const char* display = std::getenv("LOOM_DISPLAY");
  if (display != nullptr && display[0] != '\0') {
    cfg_.display_name = display;
  }
  const char* log_dir = std::getenv("LOOM_LOG_DIR");
  if (log_dir != nullptr && log_dir[0] != '\0') {
    cfg_.log_dir = log_dir;
  }
  const char* log_level = std::getenv("LOOM_LOG_LEVEL");
  if (log_level != nullptr && log_level[0] != '\0') {
    cfg_.log_level = log_level;
  }

  loaded_ = true;
  return true;
}

}  // namespace loom::desktop
