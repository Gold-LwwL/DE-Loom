#pragma once

#include <string>

namespace loom::desktop {

// Structured logging per docs/07 observability: one line per event with
// timestamp, level, module, message; errors go to stderr and file too.
// Never logs secrets (config values / credentials are never emitted).
class Logging {
 public:
  explicit Logging(const std::string& log_file, const std::string& module);
  ~Logging();

  Logging(const Logging&) = delete;
  Logging& operator=(const Logging&) = delete;

  void info(const std::string& message);
  void warn(const std::string& message);
  void error(const std::string& message);

  // Returns the current log file path (for diagnostics/status).
  const std::string& log_file() const { return log_file_; }
  const std::string& module() const { return module_; }

 private:
  void write(const char* level, const std::string& message);

  std::string log_file_;
  std::string module_;
  bool file_opened_ = false;
};

}  // namespace loom::desktop
