#include "loom/integration/application_registry.h"

#include <chrono>
#include <cstdio>
#include <utility>

#include "loom/platform/event_store.h"

namespace loom::integration {

namespace {

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

const char* state_name(ApplicationState state) {
  switch (state) {
    case ApplicationState::Unknown: return "Unknown";
    case ApplicationState::Registered: return "Registered";
    case ApplicationState::Starting: return "Starting";
    case ApplicationState::Running: return "Running";
    case ApplicationState::Focused: return "Focused";
    case ApplicationState::Unfocused: return "Unfocused";
    case ApplicationState::Minimized: return "Minimized";
    case ApplicationState::Stopping: return "Stopping";
    case ApplicationState::Stopped: return "Stopped";
    case ApplicationState::Crashed: return "Crashed";
    case ApplicationState::RecoveryPending: return "RecoveryPending";
  }
  return "Unknown";
}

const char* state_event(ApplicationState state) {
  switch (state) {
    case ApplicationState::Starting: return "application.started";
    case ApplicationState::Running: return "application.ready";
    case ApplicationState::Focused: return "application.focused";
    case ApplicationState::Unfocused: return "application.unfocused";
    case ApplicationState::Minimized: return "application.minimized";
    case ApplicationState::Stopping: return "application.stopping";
    case ApplicationState::Stopped: return "application.stopped";
    case ApplicationState::Crashed: return "application.crashed";
    case ApplicationState::RecoveryPending:
      return "application.recovered";
    default: return "application.state";
  }
}

}  // namespace

const char* to_string(ApplicationState state) { return state_name(state); }

ApplicationRegistry::~ApplicationRegistry() = default;

void ApplicationRegistry::set_event_store(loom::platform::EventStore* store) {
  std::lock_guard<std::mutex> lock(mutex_);
  events_ = store;
}

std::string ApplicationRegistry::next_event_id() {
  return "app-" + std::to_string(now_ms()) + "-" +
         std::to_string(++event_sequence_);
}

void ApplicationRegistry::emit(const std::string& type,
                               const ApplicationRecord& record,
                               const std::string& detail) {
  if (events_ == nullptr) {
    return;
  }
  loom::platform::EventEnvelope event;
  event.event_id = next_event_id();
  event.event_type = type;
  event.schema_version = 1;
  event.occurred_at_ms = now_ms();
  event.observed_at_ms = event.occurred_at_ms;
  event.source_id = "loom-application-runtime";
  event.payload = "app=" + record.application_id +
                  " name=" + record.name +
                  " pid=" + std::to_string(record.pid) +
                  " window=" + std::to_string(record.window_id) +
                  " status=" + state_name(record.state) +
                  " adapter=" + record.adapter_type +
                  (detail.empty() ? "" : " reason=" + detail);
  event.severity = record.state == ApplicationState::Crashed
                       ? loom::platform::Severity::Warning
                       : loom::platform::Severity::Info;
  events_->add_event(event);
}

bool ApplicationRegistry::register_application(
    const std::string& application_id, const std::string& name,
    const std::string& executable,
    std::unique_ptr<ApplicationAdapter> adapter) {
  if (application_id.empty() || adapter == nullptr) {
    return false;
  }
  Entry entry;
  entry.record.application_id = application_id;
  entry.record.name = name.empty() ? application_id : name;
  entry.record.executable = executable;
  entry.record.adapter_type = adapter->name();
  entry.record.state = ApplicationState::Registered;
  const auto capability = adapter->capability();
  entry.record.capabilities = capability.supported_actions;
  entry.adapter = std::shared_ptr<ApplicationAdapter>(std::move(adapter));
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (applications_.find(application_id) != applications_.end()) {
      return false;
    }
    applications_.emplace(application_id, std::move(entry));
  }
  ApplicationRecord record;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    record = applications_.at(application_id).record;
  }
  emit("application.registered", record, "registered");
  return true;
}

bool ApplicationRegistry::unregister_application(
    const std::string& application_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  return applications_.erase(application_id) > 0;
}

bool ApplicationRegistry::has_application(
    const std::string& application_id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return applications_.find(application_id) != applications_.end();
}

ApplicationAdapter* ApplicationRegistry::adapter(
    const std::string& application_id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = applications_.find(application_id);
  return it == applications_.end() ? nullptr : it->second.adapter.get();
}

bool ApplicationRegistry::start(const std::string& application_id,
                                const ApplicationLaunchSpec& spec,
                                std::string* error) {
  std::shared_ptr<ApplicationAdapter> adapter;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = applications_.find(application_id);
    if (it == applications_.end()) {
      if (error) *error = "application not registered: " + application_id;
      return false;
    }
    if (it->second.record.state == ApplicationState::Running ||
        it->second.record.state == ApplicationState::Focused) {
      return true;
    }
    it->second.record.state = ApplicationState::Starting;
    it->second.record.start_ms = now_ms();
    it->second.record.stop_ms = 0;
    it->second.record.exit_status = 0;
    it->second.record.last_error.clear();
    adapter = it->second.adapter;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    emit("application.started", applications_.at(application_id).record,
         "starting");
  }
  std::string adapter_error;
  const bool ok = adapter->start(spec);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = applications_.find(application_id);
    if (it == applications_.end()) {
      return false;
    }
    it->second.record.pid = adapter->pid();
    it->second.record.window_id = adapter->window_id();
    if (ok) {
      it->second.record.state = ApplicationState::Running;
      emit("application.ready", it->second.record, "started");
    } else {
      it->second.record.state = ApplicationState::Crashed;
      it->second.record.last_error = adapter_error.empty()
                                         ? "adapter start failed"
                                         : adapter_error;
      emit("application.crashed", it->second.record,
           it->second.record.last_error);
    }
  }
  if (!ok && error) *error = adapter_error.empty() ? "start failed" : adapter_error;
  return ok;
}

bool ApplicationRegistry::stop(const std::string& application_id,
                               int timeout_ms, std::string* error) {
  std::shared_ptr<ApplicationAdapter> adapter;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = applications_.find(application_id);
    if (it == applications_.end()) {
      if (error) *error = "application not registered: " + application_id;
      return false;
    }
    if (it->second.record.state == ApplicationState::Registered) {
      it->second.record.state = ApplicationState::Stopped;
      it->second.record.stop_ms = now_ms();
      return true;
    }
    if (it->second.record.state == ApplicationState::Stopped ||
        it->second.record.state == ApplicationState::Crashed) {
      return true;
    }
    it->second.record.state = ApplicationState::Stopping;
    adapter = it->second.adapter;
  }
  std::string adapter_error;
  const bool ok = adapter->stop(timeout_ms);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = applications_.find(application_id);
    if (it == applications_.end()) {
      return false;
    }
    it->second.record.state = ok ? ApplicationState::Stopped
                                 : ApplicationState::Crashed;
    it->second.record.stop_ms = now_ms();
    it->second.record.last_error = ok ? "" : "stop failed";
    emit(ok ? "application.stopped" : "application.crashed",
         it->second.record, ok ? "stopped" : "stop failed");
  }
  if (!ok && error) *error = "stop failed";
  return ok;
}

bool ApplicationRegistry::perform(
    const std::string& application_id, const std::string& action,
    const std::map<std::string, std::string>& params, std::string* error) {
  if (action == "launch") {
    ApplicationLaunchSpec spec;
    for (const auto& [key, value] : params) {
      if (key == "args") {
        std::string current;
        for (char c : value) {
          if (c == ' ') {
            if (!current.empty()) spec.args.push_back(current);
            current.clear();
          } else {
            current += c;
          }
        }
        if (!current.empty()) spec.args.push_back(current);
      } else if (key.rfind("env.", 0) == 0) {
        spec.env[key.substr(4)] = value;
      }
    }
    return start(application_id, spec, error);
  }
  if (action == "close" || action == "stop") {
    return stop(application_id, 1000, error);
  }
  std::shared_ptr<ApplicationAdapter> adapter;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = applications_.find(application_id);
    if (it == applications_.end()) {
      if (error) *error = "application not registered: " + application_id;
      return false;
    }
    adapter = it->second.adapter;
  }
  const bool ok = adapter->perform(action, params);
  if (!ok && error) *error = "action unsupported: " + action;
  return ok;
}

bool ApplicationRegistry::poll() {
  std::vector<std::pair<std::string, std::shared_ptr<ApplicationAdapter>>>
      entries;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    entries.reserve(applications_.size());
    for (const auto& [id, entry] : applications_) {
      entries.emplace_back(id, entry.adapter);
    }
  }
  bool all_ok = true;
  for (const auto& [id, adapter] : entries) {
    const ApplicationState previous = adapter->state();
    const bool ok = adapter->poll();
    const ApplicationState current = adapter->state();
    if (!ok) all_ok = false;
    if (previous != current) {
      update_state(id, current,
                   current == ApplicationState::Crashed ? "process exited"
                                                        : "adapter poll");
    }
  }
  return all_ok;
}

bool ApplicationRegistry::update_state(const std::string& application_id,
                                       ApplicationState state,
                                       const std::string& reason) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = applications_.find(application_id);
  if (it == applications_.end()) {
    return false;
  }
  it->second.record.state = state;
  if (state == ApplicationState::Stopped ||
      state == ApplicationState::Crashed) {
    it->second.record.stop_ms = now_ms();
  }
  if (!reason.empty()) it->second.record.last_error = reason;
  emit(state_event(state), it->second.record, reason);
  return true;
}

bool ApplicationRegistry::record_window(const std::string& application_id,
                                        uint64_t window_id, pid_t pid) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = applications_.find(application_id);
  if (it == applications_.end()) {
    return false;
  }
  it->second.record.window_id = window_id;
  if (pid > 0) it->second.record.pid = pid;
  emit("application.ready", it->second.record, "window recorded");
  return true;
}

std::vector<ApplicationRecord> ApplicationRegistry::list() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<ApplicationRecord> result;
  result.reserve(applications_.size());
  for (const auto& [id, entry] : applications_) {
    (void)id;
    result.push_back(entry.record);
  }
  return result;
}

bool ApplicationRegistry::get(const std::string& application_id,
                              ApplicationRecord& out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = applications_.find(application_id);
  if (it == applications_.end()) {
    return false;
  }
  out = it->second.record;
  return true;
}

bool ApplicationRegistry::find_by_pid(pid_t pid,
                                      ApplicationRecord& out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& [id, entry] : applications_) {
    (void)id;
    if (entry.record.pid == pid) {
      out = entry.record;
      return true;
    }
  }
  return false;
}

bool ApplicationRegistry::find_by_window(uint64_t window_id,
                                         ApplicationRecord& out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& [id, entry] : applications_) {
    (void)id;
    if (entry.record.window_id == window_id) {
      out = entry.record;
      return true;
    }
  }
  return false;
}

std::vector<std::string> ApplicationRegistry::capabilities(
    const std::string& application_id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = applications_.find(application_id);
  return it == applications_.end() ? std::vector<std::string>{}
                                   : it->second.record.capabilities;
}

CallbackApplicationAdapter::CallbackApplicationAdapter(
    std::string name, ApplicationCapability capability, StartFn start,
    StopFn stop, PerformFn perform, StateFn state, PidFn pid, WindowFn window)
    : name_(std::move(name)), capability_(std::move(capability)),
      start_(std::move(start)), stop_(std::move(stop)),
      perform_(std::move(perform)), state_(std::move(state)),
      pid_(std::move(pid)), window_(std::move(window)) {}

std::string CallbackApplicationAdapter::name() const { return name_; }

ApplicationCapability CallbackApplicationAdapter::capability() const {
  return capability_;
}

bool CallbackApplicationAdapter::start() {
  return start(ApplicationLaunchSpec{});
}

bool CallbackApplicationAdapter::start(const ApplicationLaunchSpec& spec) {
  std::string error;
  return start_ ? start_(spec, &error) : false;
}

bool CallbackApplicationAdapter::stop() { return stop(1000); }

bool CallbackApplicationAdapter::stop(int timeout_ms) {
  std::string error;
  return stop_ ? stop_(timeout_ms, &error) : false;
}

bool CallbackApplicationAdapter::perform(const std::string& action) {
  return perform(action, {});
}

bool CallbackApplicationAdapter::perform(
    const std::string& action,
    const std::map<std::string, std::string>& params) {
  std::string error;
  return perform_ ? perform_(action, params, &error) : false;
}

ApplicationState CallbackApplicationAdapter::state() const {
  return state_ ? state_() : ApplicationState::Unknown;
}

pid_t CallbackApplicationAdapter::pid() const { return pid_ ? pid_() : 0; }

uint64_t CallbackApplicationAdapter::window_id() const {
  return window_ ? window_() : 0;
}

bool CallbackApplicationAdapter::poll() { return true; }

}  // namespace loom::integration
