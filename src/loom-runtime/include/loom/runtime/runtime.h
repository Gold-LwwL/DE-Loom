#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "loom/platform/event_bus.h"

namespace loom::runtime {

class ApplicationRuntime;  // fwd decl (RunnableModule references it)

// Runtime errors (docs/02: clear error model with kinds and detail).
struct RuntimeError {
  enum class Kind { Ok, InitFailed, CloseFailed, InvalidState };
  Kind kind = Kind::Ok;
  std::string message;
  std::string detail;
};

// Module health (docs/02 stable interface: health state).
struct RuntimeHealth {
  bool ok = false;
  std::string detail;
  std::string error;
  // healthy | degraded | failed | stopped
  std::string state = "stopped";
};

struct InitResult {
  bool ok = false;
  std::string detail;
  std::string error;
};

struct CloseResult {
  bool ok = false;
  std::string detail;
  std::string error;
};

// Event emitted by the runtime to the desktop/diagnostics (docs/02 unified interface).
struct RuntimeModuleEvent {
  std::string type;
  std::string module;
  std::string detail;
  int64_t seq = 0;
  RuntimeError error;
  bool has_error = false;
};

using RuntimeModuleEventHandler = std::function<bool(const RuntimeModuleEvent&)>;

// Domain module lifecycle interface (adapted from each domain module).
class RunnableModule {
 public:
  RunnableModule() = default;
  const char* name = "";

  ~RunnableModule();
  RunnableModule(const RunnableModule&) = delete;
  RunnableModule& operator=(const RunnableModule&) = delete;

  virtual InitResult Init(ApplicationRuntime& runtime, void* ctx = nullptr) = 0;
  virtual CloseResult Close(ApplicationRuntime& runtime) = 0;
  virtual RuntimeHealth Health() = 0;
  virtual void Subscribe(RuntimeModuleEventHandler handler) = 0;
};

// Runtime configuration (docs/13 build configs; ADR-001).
struct RuntimeConfig {
  // Called at start(): creates a RunnableModule, decides whether to keep it
  // (return true). Invocation order is startup registration order; modules are
  // appended to modules_ in the same order (ADR-001 confirm: startup config
  // callback registration).
  std::vector<std::function<bool(RunnableModule*&, std::vector<RunnableModule*>&)>> module_registrars;
  int64_t event_buffer_capacity = 1024;
  bool enable_event_subscribing = true;
};

// Unified runtime state snapshot (docs/02 stable interface: unified state).
struct RuntimeStateSnapshot {
  std::map<std::string, RuntimeHealth> modules;
  std::set<std::string> subscriptions;
  std::string last_error;
  int64_t event_count = 0;
  int64_t sequence = 0;
};

// Application Runtime: owns module lifecycle, module event subscription,
// unified runtime state and lifecycle management. Does not execute business
// tasks for Brain (ADR-001).
class ApplicationRuntime {
 public:
  explicit ApplicationRuntime(const RuntimeConfig& config);
  ~ApplicationRuntime();

  ApplicationRuntime(const ApplicationRuntime&) = delete;
  ApplicationRuntime& operator=(const ApplicationRuntime&) = delete;

  // Starts all registered modules in registration order, subscribes module
  // events, and enables the runtime event subscription to domain events.
  // Returns false if any module fails to start. Failures are isolated so a
  // single module failure does not abort the others.
  bool start();

  // Closes all modules in reverse registration order, isolated on failure.
  bool stop();

  RuntimeStateSnapshot state() const;
  bool health_ok() const;

  // Records a runtime event (used by module event subscription and diagnostics).
  void record_event(const RuntimeModuleEvent& event);

  // Exposes the runtime-owned event bus (domain events are recorded through it).
  const loom::platform::EventBus& event_bus() const;
  loom::platform::EventBus& event_bus();

 private:
  bool start_modules();
  bool close_modules_reverse();
  void handle_module_event(const RuntimeModuleEvent& event);
  void emit(const RuntimeModuleEvent& event);
  mutable std::recursive_mutex mutex_;
  RuntimeConfig config_;
  loom::platform::EventBus events_;
  std::vector<RunnableModule*> modules_;
  std::vector<std::string> registration_order_;
  bool resident_ = false;
  bool all_ok_ = true;
  RuntimeStateSnapshot snapshot_;
  int64_t sequence_ = 0;
};

}  // namespace loom::runtime
