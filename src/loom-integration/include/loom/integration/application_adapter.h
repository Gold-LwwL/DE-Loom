#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <sys/types.h>

namespace loom::integration {

// Application capability declaration (docs/10 §2).
struct ApplicationCapability {
  std::string name;
  std::string version;
  std::vector<std::string> supported_actions;
};

enum class ApplicationState {
  Unknown,
  Registered,
  Starting,
  Running,
  Focused,
  Unfocused,
  Minimized,
  Stopping,
  Stopped,
  Crashed,
  RecoveryPending,
};

const char* to_string(ApplicationState state);

struct ApplicationLaunchSpec {
  std::vector<std::string> args;
  std::map<std::string, std::string> env;
};

// Application Adapter: wraps an external application for embedding or
// control. Each adapter declares its capability range and is responsible
// for its own lifecycle.
class ApplicationAdapter {
 public:
  virtual ~ApplicationAdapter() = default;

  virtual std::string name() const = 0;
  virtual ApplicationCapability capability() const = 0;

  // Launches or attaches to the application. Returns false on failure.
  virtual bool start() = 0;

  // Requests the application to perform an action. Returns false if the
  // action is not supported.
  virtual bool perform(const std::string& action) = 0;

  // Stops the application (if owned). Returns false if already stopped.
  virtual bool stop() = 0;

  // Extended lifecycle interface. Defaults preserve source compatibility with
  // existing simple adapters.
  virtual bool start(const ApplicationLaunchSpec& spec) { return start(); }
  virtual bool stop(int timeout_ms) { return stop(); }
  virtual bool perform(const std::string& action,
                       const std::map<std::string, std::string>& params) {
    (void)params;
    return perform(action);
  }
  virtual ApplicationState state() const { return ApplicationState::Unknown; }
  virtual pid_t pid() const { return 0; }
  virtual uint64_t window_id() const { return 0; }
  virtual bool poll() { return true; }
};

}  // namespace loom::integration
