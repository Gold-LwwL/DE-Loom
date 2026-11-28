#include "loom/desktop/logging.h"

#include <cstdio>
#include <ctime>
#include <mutex>
#include <string>

#include <sys/stat.h>

namespace loom::desktop {

namespace {

std::mutex g_log_mutex;

std::string now_iso8601() {
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
  localtime_r(&t, &tm);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tm);
  return buf;
}

// Creates the parent directory of the log file if needed.
void ensure_parent_dir(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos || slash == 0) {
    return;
  }
  const std::string dir = path.substr(0, slash);
  ::mkdir(dir.c_str(), 0700);
}

}  // namespace

Logging::Logging(const std::string& log_file, const std::string& module)
    : log_file_(log_file), module_(module) {
  ensure_parent_dir(log_file_);
  // Touch the log file so diagnostics exist even if the process crashes
  // before the first message (P1 acceptance: abnormal exit has logs).
  std::FILE* probe = std::fopen(log_file_.c_str(), "a");
  if (probe != nullptr) {
    std::fclose(probe);
    file_opened_ = true;
  }
}

Logging::~Logging() = default;

void Logging::write(const char* level, const std::string& message) {
  std::lock_guard<std::mutex> lock(g_log_mutex);
  const std::string line = now_iso8601() + " [" + level + "] [" + module_ +
                           "] " + message + "\n";
  if (level == std::string("ERROR") || level == std::string("WARN")) {
    std::fputs(line.c_str(), stderr);
  }
  if (file_opened_) {
    std::FILE* f = std::fopen(log_file_.c_str(), "a");
    if (f != nullptr) {
      std::fputs(line.c_str(), f);
      std::fclose(f);
    }
  }
}

void Logging::info(const std::string& message) { write("INFO", message); }
void Logging::warn(const std::string& message) { write("WARN", message); }
void Logging::error(const std::string& message) { write("ERROR", message); }

}  // namespace loom::desktop
