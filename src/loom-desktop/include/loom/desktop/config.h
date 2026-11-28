#pragma once

#include <string>

namespace loom::desktop {

// Minimal desktop configuration: simple key=value text file plus environment
// variable overrides (docs/12: configuration stays plain, no private format).
// Example config file content:
//   display_name=loom
//   log_dir=$HOME/.loom
//   log_level=info
struct DesktopConfig {
  std::string display_name = "loom";
  std::string log_dir = "";   // expanded to home dir if empty
  std::string log_level = "info";
  std::string config_file;    // resolved config file path
};

class ConfigLoader {
 public:
  explicit ConfigLoader(const std::string& path_override = "");

  // Loads the config file (if present) and applies environment overrides.
  // Returns false only on an unreadable config file (uses defaults otherwise).
  bool load();

  const DesktopConfig& config() const { return cfg_; }
  const std::string& config_file() const { return path_; }

 private:
  std::string path_;
  DesktopConfig cfg_;
  bool loaded_ = false;
};

}  // namespace loom::desktop
