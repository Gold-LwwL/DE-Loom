#pragma once

#include <string>
#include <vector>

namespace loom::integration {

// Application capability declaration (docs/10 §2).
struct ApplicationCapability {
  std::string name;
  std::string version;
  std::vector<std::string> supported_actions;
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
};

}  // namespace loom::integration