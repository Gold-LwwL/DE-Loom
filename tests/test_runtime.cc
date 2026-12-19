// Unit test: ApplicationRuntime module lifecycle, reverse close, startup
// isolation, health, module event subscription and unified state (ADR-001).
#include "loom/runtime/runtime.h"

#include <cassert>
#include <cstdio>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

std::vector<std::string>* g_close_order = nullptr;

class StubModule : public loom::runtime::RunnableModule {
 public:
  explicit StubModule(std::string name_storage)
      : name_(std::move(name_storage)) {
    name = name_.c_str();
  }

  loom::runtime::InitResult Init(loom::runtime::ApplicationRuntime&,
                                 void* ctx = nullptr) override {
    if (name_ == "fail") {
      init_failed_ = true;
      ok_ = false;
      return {false, "init_failed", "stub init failed (injected)"};
    }
    ok_ = true;
    return {true, "", ""};
  }

  loom::runtime::CloseResult Close(loom::runtime::ApplicationRuntime&) override {
    if (g_close_order) g_close_order->push_back(name_);
    ok_ = name_ != "closefail";
    return {ok_, "", ok_ ? "" : "close failed"};
  }

  loom::runtime::RuntimeHealth Health() override {
    return loom::runtime::RuntimeHealth{ok_, "", ""};
  }

  void Subscribe(loom::runtime::RuntimeModuleEventHandler handler) override {
    if (!handler) {
      return;
    }
    handler(loom::runtime::RuntimeModuleEvent{
        "runtime.module.ping", name_, "ping", 0,
        loom::runtime::RuntimeError{loom::runtime::RuntimeError::Kind::Ok, "", ""},
        false});
  }

  bool init_failed_ = false;

 private:
  std::string name_;
  bool ok_ = true;
};

using RuntimeModulePtr = loom::runtime::RunnableModule*;

// Creates a StubModule in registration order and returns true (keep).
std::function<bool(RuntimeModulePtr&, std::vector<RuntimeModulePtr>&)> keep(
    std::string name) {
  return [name](RuntimeModulePtr& module,
                 std::vector<RuntimeModulePtr>& out) {
    module = new StubModule(name);
    out.push_back(module);
    return true;
  };
}

}  // namespace

int main() {
  // --- Test 1: clean start/stop with unified state and health ---
  g_close_order = new std::vector<std::string>();
  loom::runtime::RuntimeConfig cfg;
  cfg.module_registrars.push_back(keep("A"));
  cfg.module_registrars.push_back(keep("B"));
  loom::runtime::ApplicationRuntime runtime(cfg);
  assert(runtime.start() == true);
  {
    const loom::runtime::RuntimeStateSnapshot state = runtime.state();
    assert(state.modules.at("A").ok);
    assert(state.modules.at("B").ok);
    // Two healthy modules subscribe; each subscription records one module
    // event in the unified state.
    assert(state.event_count == 2);
    assert(runtime.health_ok() == true);
  }
  assert(runtime.stop() == true);
  assert(runtime.health_ok() == false);
  assert(g_close_order->size() == 2);
  assert(g_close_order->back() == "A");  // closed reverse: B then A

  // --- Test 2: single module init failure is isolated; others still start ---
  g_close_order->clear();
  cfg.module_registrars.clear();
  cfg.module_registrars.push_back(keep("fail"));
  cfg.module_registrars.push_back(keep("A"));
  cfg.module_registrars.push_back(keep("B"));
  loom::runtime::ApplicationRuntime runtime2(cfg);
  assert(runtime2.start() == false);
  {
    const loom::runtime::RuntimeStateSnapshot state = runtime2.state();
    assert(state.modules.at("fail").ok == false);
    assert(state.modules.at("A").ok);
    assert(state.modules.at("B").ok);
    assert(state.event_count >= 1);
    assert(runtime2.health_ok() == false);
  }
  assert(runtime2.stop() == true);
  assert(g_close_order->size() == 3);  // B, A, fail

  // --- Test 3: module event subscription records event and publishes to bus ---
  g_close_order->clear();
  cfg.module_registrars.clear();
  cfg.module_registrars.push_back(keep("E"));
  loom::runtime::ApplicationRuntime runtime3(cfg);
  assert(runtime3.start() == true);
  {
    const loom::runtime::RuntimeStateSnapshot state = runtime3.state();
    assert(state.event_count == 1);
    assert(state.subscriptions.count("E") == 1);
    assert(runtime3.health_ok() == true);
    const loom::platform::EventBus& bus = runtime3.event_bus();
    assert(bus.published_count() >= 1);
  }
  assert(runtime3.stop() == true);

  // --- Test 4: record_event records runtime diagnostics ---
  g_close_order->clear();
  cfg.module_registrars.clear();
  cfg.module_registrars.push_back(keep("C"));
  loom::runtime::ApplicationRuntime runtime4(cfg);
  assert(runtime4.start() == true);
  runtime4.record_event(loom::runtime::RuntimeModuleEvent{
      "runtime.diag", "C", "check", 0,
      loom::runtime::RuntimeError{loom::runtime::RuntimeError::Kind::Ok, "", ""},
      false});
  {
    const loom::runtime::RuntimeStateSnapshot state = runtime4.state();
    // One module-subscription event plus the explicit record_event call.
    assert(state.event_count == 2);
    assert(state.subscriptions.count("C") == 1);
    assert(runtime4.health_ok() == true);
  }
  assert(runtime4.stop() == true);

  // --- Test 5: close failures are accumulated and do not stop other closes ---
  g_close_order->clear();
  cfg.module_registrars.clear();
  cfg.module_registrars.push_back(keep("A"));
  cfg.module_registrars.push_back(keep("closefail"));
  loom::runtime::ApplicationRuntime runtime5(cfg);
  assert(runtime5.start() == true);
  assert(runtime5.stop() == false);
  assert(g_close_order->size() == 2);
  assert(g_close_order->back() == "A");

  std::printf("runtime_test OK\n");
  return 0;
}
