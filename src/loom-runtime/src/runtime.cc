#include "loom/runtime/runtime.h"

#include <cstdint>
#include <iostream>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace loom::runtime {

RunnableModule::~RunnableModule() = default;

ApplicationRuntime::ApplicationRuntime(const RuntimeConfig& config)
    : config_(config), events_(), all_ok_(true), snapshot_(), sequence_(0) {}

ApplicationRuntime::~ApplicationRuntime() {
  stop();
  mutex_.lock();
  resident_ = false;
  all_ok_ = true;
  snapshot_ = RuntimeStateSnapshot{};
  sequence_ = 0;
  mutex_.unlock();
}

bool ApplicationRuntime::start() {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  if (resident_) {
    all_ok_ = false;
    return false;
  }
  // Clear any partially registered state so a restart starts clean.
  registration_order_.clear();
  modules_.clear();
  snapshot_ = RuntimeStateSnapshot{};
  sequence_ = 0;
  bool ok = start_modules();
  resident_ = ok;
  all_ok_ = ok;
  return ok;
}

bool ApplicationRuntime::stop() {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  bool ok = close_modules_reverse();
  resident_ = false;
  all_ok_ = ok;
  modules_.clear();
  registration_order_.clear();
  snapshot_ = RuntimeStateSnapshot{};
  sequence_ = 0;
  return ok;
}

bool ApplicationRuntime::start_modules() {
  // Gather every module created by the registrars in creation order.
  std::vector<RunnableModule*> created;
  bool all_ok = true;
  for (const auto& registrar : config_.module_registrars) {
    if (!registrar) {
      continue;
    }
    RunnableModule* module = nullptr;
    std::vector<RunnableModule*> created_now;
    if (!registrar(module, created_now)) {
      all_ok = false;  // declined module is not started
      continue;
    }
    created.insert(created.end(), created_now.begin(), created_now.end());
  }
  for (RunnableModule* m : created) {
    modules_.push_back(m);
    registration_order_.push_back(m->name);
  }
  // Initialize each module in creation order; a failing module is isolated:
  // record a failed event (so unified state reflects the failure) but does
  // not prevent the remaining modules from starting.
  struct ModuleStart {
    RunnableModule* module = nullptr;
    bool ok = false;
  };
  std::vector<ModuleStart> started;
  for (RunnableModule* m : created) {
    InitResult result = m->Init(*this, nullptr);
    started.emplace_back(m, result.ok);
    if (!result.ok) {
      all_ok = false;
      emit(RuntimeModuleEvent{
          "runtime.module.init_failed", m->name, result.error, 0,
          RuntimeError{RuntimeError::Kind::InitFailed, "", result.error},
          true});
    }
  }
  // Subscribe module events for healthy modules only, so the unified health
  // snapshot stays consistent with subscription state.
  if (config_.enable_event_subscribing) {
    for (const auto& entry : started) {
      if (!entry.ok) {
        continue;
      }
      entry.module->Subscribe([this](const RuntimeModuleEvent& ev) -> bool {
        handle_module_event(ev);
        return true;
      });
    }
  }
  return all_ok;
}

bool ApplicationRuntime::close_modules_reverse() {
  std::vector<std::pair<RunnableModule*, std::string>> order;
  order.reserve(modules_.size());
  for (auto it = modules_.rbegin(); it != modules_.rend(); ++it) {
    order.emplace_back(*it, (*it)->name);
  }
  bool all_ok = true;
  for (const auto& entry : order) {
    CloseResult close_result = entry.first->Close(*this);
    if (!close_result.ok) {
      all_ok = false;
      snapshot_.modules[entry.second] = RuntimeHealth{
          false, "", close_result.detail, "failed"};
      emit(RuntimeModuleEvent{
          "runtime.module.close_failed", entry.second, close_result.detail, 0,
          RuntimeError{RuntimeError::Kind::CloseFailed, "", close_result.detail},
          true});
      continue;  // isolated: continue closing remaining modules
    }
    snapshot_.modules[entry.second] = RuntimeHealth{true, "", "", "stopped"};
  }
  return all_ok;
}

void ApplicationRuntime::handle_module_event(const RuntimeModuleEvent& event) {
  emit(event);
}

void ApplicationRuntime::emit(const RuntimeModuleEvent& event) {
  ++sequence_;
  RuntimeModuleEvent emitted = event;
  emitted.seq = sequence_;
  snapshot_.event_count++;
  snapshot_.subscriptions.insert(emitted.module);
  if (emitted.has_error) {
    snapshot_.last_error = emitted.detail;
    snapshot_.modules[emitted.module] = RuntimeHealth{
        false, "", emitted.error.message, "failed"};
  } else {
    snapshot_.last_error.clear();
    snapshot_.modules[emitted.module] = RuntimeHealth{true, "", "", "healthy"};
  }
  loom::platform::EventEnvelope envelope;
  envelope.event_id = "runtime." + emitted.type;
  envelope.event_type = emitted.type;
  envelope.source_id = "loom-runtime";
  envelope.severity = loom::platform::Severity::Info;
  envelope.payload = emitted.module + "|" + emitted.type + "|" + emitted.detail;
  events_.publish(envelope);
}

void ApplicationRuntime::record_event(const RuntimeModuleEvent& event) { emit(event); }

const loom::platform::EventBus& ApplicationRuntime::event_bus() const {
  return events_;
}

loom::platform::EventBus& ApplicationRuntime::event_bus() { return events_; }

RuntimeStateSnapshot ApplicationRuntime::state() const {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  return snapshot_;
}

bool ApplicationRuntime::health_ok() const {
  std::lock_guard<std::recursive_mutex> lock(mutex_);
  // Health is meaningful when the runtime is resident and all modules are
  // healthy.
  return resident_ && all_ok_;
}

}  // namespace loom::runtime
