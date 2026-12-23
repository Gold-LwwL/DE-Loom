#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "loom/integration/application_adapter.h"

namespace loom::platform {
class EventStore;
}

namespace loom::integration {

struct ApplicationRecord {
  std::string application_id;
  std::string name;
  std::string executable;
  pid_t pid = 0;
  uint64_t window_id = 0;
  std::string adapter_type;
  std::vector<std::string> capabilities;
  ApplicationState state = ApplicationState::Registered;
  int64_t start_ms = 0;
  int64_t stop_ms = 0;
  int exit_status = 0;
  int recovery_count = 0;
  std::string last_error;
};

// Owns application identities, adapters and lifecycle state. The desktop
// supplies an X11 embedding callback adapter; ordinary processes can use
// ProcessApplicationAdapter.
class ApplicationRegistry {
 public:
  ApplicationRegistry() = default;
  ~ApplicationRegistry();

  ApplicationRegistry(const ApplicationRegistry&) = delete;
  ApplicationRegistry& operator=(const ApplicationRegistry&) = delete;

  void set_event_store(loom::platform::EventStore* store);

  bool register_application(const std::string& application_id,
                            const std::string& name,
                            const std::string& executable,
                            std::unique_ptr<ApplicationAdapter> adapter);
  bool unregister_application(const std::string& application_id);
  bool has_application(const std::string& application_id) const;
  ApplicationAdapter* adapter(const std::string& application_id) const;

  bool start(const std::string& application_id,
             const ApplicationLaunchSpec& spec, std::string* error = nullptr);
  bool stop(const std::string& application_id, int timeout_ms = 1000,
            std::string* error = nullptr);
  bool perform(const std::string& application_id, const std::string& action,
               const std::map<std::string, std::string>& params = {},
               std::string* error = nullptr);
  bool poll();

  bool update_state(const std::string& application_id, ApplicationState state,
                    const std::string& reason = "");
  bool record_window(const std::string& application_id, uint64_t window_id,
                     pid_t pid);

  std::vector<ApplicationRecord> list() const;
  bool get(const std::string& application_id, ApplicationRecord& out) const;
  bool find_by_pid(pid_t pid, ApplicationRecord& out) const;
  bool find_by_window(uint64_t window_id, ApplicationRecord& out) const;
  std::vector<std::string> capabilities(const std::string& application_id) const;

 private:
  struct Entry {
    ApplicationRecord record;
    std::shared_ptr<ApplicationAdapter> adapter;
  };
  void emit(const std::string& type, const ApplicationRecord& record,
            const std::string& detail = "");
  std::string next_event_id();

  mutable std::mutex mutex_;
  std::map<std::string, Entry> applications_;
  loom::platform::EventStore* events_ = nullptr;
  uint64_t event_sequence_ = 0;
};

// Callback adapter used by the desktop to route start/stop/perform through the
// UI thread queue while keeping X11 ownership in LoomDesktop.
class CallbackApplicationAdapter : public ApplicationAdapter {
 public:
  using StartFn = std::function<bool(const ApplicationLaunchSpec&,
                                     std::string*)>;
  using StopFn = std::function<bool(int, std::string*)>;
  using PerformFn = std::function<bool(
      const std::string&, const std::map<std::string, std::string>&,
      std::string*)>;
  using StateFn = std::function<ApplicationState()>;
  using PidFn = std::function<pid_t()>;
  using WindowFn = std::function<uint64_t()>;

  CallbackApplicationAdapter(std::string name,
                             ApplicationCapability capability,
                             StartFn start, StopFn stop,
                             PerformFn perform = {}, StateFn state = {},
                             PidFn pid = {}, WindowFn window = {});

  std::string name() const override;
  ApplicationCapability capability() const override;
  bool start() override;
  bool start(const ApplicationLaunchSpec& spec) override;
  bool stop() override;
  bool stop(int timeout_ms) override;
  bool perform(const std::string& action) override;
  bool perform(const std::string& action,
               const std::map<std::string, std::string>& params) override;
  ApplicationState state() const override;
  pid_t pid() const override;
  uint64_t window_id() const override;
  bool poll() override;

 private:
  std::string name_;
  ApplicationCapability capability_;
  StartFn start_;
  StopFn stop_;
  PerformFn perform_;
  StateFn state_;
  PidFn pid_;
  WindowFn window_;
};

// X11 embedding adapter: the actual reparent/focus calls stay in the desktop
// callback; this type records the X11 identity and lifecycle state.
class X11ApplicationAdapter final : public CallbackApplicationAdapter {
 public:
  using CallbackApplicationAdapter::CallbackApplicationAdapter;
};

}  // namespace loom::integration
