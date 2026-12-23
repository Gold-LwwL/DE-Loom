#include "loom/desktop/session_runtime.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <utility>

namespace loom::desktop {

namespace {

using loom::runtime::ApplicationRuntime;
using loom::runtime::CloseResult;
using loom::runtime::InitResult;
using loom::runtime::RuntimeHealth;
using loom::runtime::RuntimeModuleEvent;
using loom::runtime::RuntimeModuleEventHandler;
using loom::runtime::RunnableModule;

class EventStoreModule final : public RunnableModule {
 public:
  explicit EventStoreModule(loom::platform::EventStore& store)
      : store_(store), name_("EventStore") {
    name = name_.c_str();
  }

  InitResult Init(ApplicationRuntime&, void*) override {
    ok_ = store_.open(path_);
    return {ok_, ok_ ? "" : "open failed", ok_ ? "" : path_};
  }

  CloseResult Close(ApplicationRuntime&) override {
    store_.close();
    ok_ = true;
    return {true, "", ""};
  }

  RuntimeHealth Health() override {
    return {ok_, "", ok_ ? "" : "not open", ok_ ? "healthy" : "failed"};
  }

  void Subscribe(RuntimeModuleEventHandler handler) override {
    if (handler) {
      handler(RuntimeModuleEvent{"runtime.module.ping", name_, "ping", 0,
                                 loom::runtime::RuntimeError{}, false});
    }
  }

  void set_path(const std::string& path) { path_ = path; }

 private:
  loom::platform::EventStore& store_;
  std::string path_;
  std::string name_;
  bool ok_ = false;
};

class QuestionStoreModule final : public RunnableModule {
 public:
  explicit QuestionStoreModule(loom::platform::QuestionStore& store)
      : store_(store), name_("QuestionStore") {
    name = name_.c_str();
  }

  InitResult Init(ApplicationRuntime&, void*) override {
    ok_ = store_.open(path_);
    return {ok_, ok_ ? "" : "open failed", ok_ ? "" : path_};
  }

  CloseResult Close(ApplicationRuntime&) override {
    store_.close();
    ok_ = true;
    return {true, "", ""};
  }

  RuntimeHealth Health() override {
    return {ok_, "", ok_ ? "" : "not open", ok_ ? "healthy" : "failed"};
  }

  void Subscribe(RuntimeModuleEventHandler handler) override {
    if (handler) {
      handler(RuntimeModuleEvent{"runtime.module.ping", name_, "ping", 0,
                                 loom::runtime::RuntimeError{}, false});
    }
  }

  void set_path(const std::string& path) { path_ = path; }

 private:
  loom::platform::QuestionStore& store_;
  std::string path_;
  std::string name_;
  bool ok_ = false;
};

class ObjectStoreModule final : public RunnableModule {
 public:
  explicit ObjectStoreModule(loom::object::ObjectStore& store)
      : store_(store), name_("ObjectStore") {
    name = name_.c_str();
  }

  InitResult Init(ApplicationRuntime&, void*) override {
    ok_ = store_.open(path_);
    return {ok_, ok_ ? "" : "open failed", ok_ ? "" : path_};
  }

  CloseResult Close(ApplicationRuntime&) override {
    store_.close();
    ok_ = true;
    return {true, "", ""};
  }

  RuntimeHealth Health() override {
    return {ok_, "", ok_ ? "" : "not open", ok_ ? "healthy" : "failed"};
  }

  void Subscribe(RuntimeModuleEventHandler handler) override {
    if (handler) {
      handler(RuntimeModuleEvent{"runtime.module.ping", name_, "ping", 0,
                                 loom::runtime::RuntimeError{}, false});
    }
  }

  void set_path(const std::string& path) { path_ = path; }

 private:
  loom::object::ObjectStore& store_;
  std::string path_;
  std::string name_;
  bool ok_ = false;
};

class TaskStoreModule final : public RunnableModule {
 public:
  TaskStoreModule(loom::task::TaskStore& store,
                  loom::platform::EventStore& events)
      : store_(store), events_(events), name_("TaskStore") {
    name = name_.c_str();
  }

  InitResult Init(ApplicationRuntime&, void*) override {
    ok_ = store_.open(path_);
    if (ok_) {
      store_.set_envelope_sink([this](const loom::platform::EventEnvelope& event) {
        events_.add_event(event);
      });
    }
    return {ok_, ok_ ? "" : "open failed", ok_ ? "" : path_};
  }

  CloseResult Close(ApplicationRuntime&) override {
    store_.set_envelope_sink(nullptr);
    store_.close();
    ok_ = true;
    return {true, "", ""};
  }

  RuntimeHealth Health() override {
    return {ok_, "", ok_ ? "" : "not open", ok_ ? "healthy" : "failed"};
  }

  void Subscribe(RuntimeModuleEventHandler handler) override {
    if (handler) {
      handler(RuntimeModuleEvent{"runtime.module.ping", name_, "ping", 0,
                                 loom::runtime::RuntimeError{}, false});
    }
  }

  void set_path(const std::string& path) { path_ = path; }

 private:
  loom::task::TaskStore& store_;
  loom::platform::EventStore& events_;
  std::string path_;
  std::string name_;
  bool ok_ = false;
};

class OperationEngineModule final : public RunnableModule {
 public:
  explicit OperationEngineModule(loom::interaction::OperationEngine& engine)
      : engine_(engine), name_("OperationEngine") {
    name = name_.c_str();
  }

  InitResult Init(ApplicationRuntime&, void*) override {
    ok_ = true;
    return {true, "", ""};
  }

  CloseResult Close(ApplicationRuntime&) override {
    ok_ = true;
    return {true, "", ""};
  }

  RuntimeHealth Health() override {
    return {ok_, "", ok_ ? "" : "stopped", ok_ ? "healthy" : "failed"};
  }

  void Subscribe(RuntimeModuleEventHandler handler) override {
    if (handler) {
      handler(RuntimeModuleEvent{"runtime.module.ping", name_, "ping", 0,
                                 loom::runtime::RuntimeError{}, false});
    }
  }

 private:
  loom::interaction::OperationEngine& engine_;
  std::string name_;
  bool ok_ = false;
};

class BrainModule final : public RunnableModule {
 public:
  explicit BrainModule(loom::brain::Brain& brain)
      : brain_(brain), name_("Brain") {
    name = name_.c_str();
  }

  InitResult Init(ApplicationRuntime& runtime, void*) override {
    brain_.recover();
    brain_.start_patrol(60000);
    ok_ = true;
    return {true, "", ""};
  }

  CloseResult Close(ApplicationRuntime&) override {
    brain_.stop_patrol();
    ok_ = true;
    return {true, "", ""};
  }

  RuntimeHealth Health() override {
    return {ok_, "", ok_ ? "" : "stopped", ok_ ? "healthy" : "failed"};
  }

  void Subscribe(RuntimeModuleEventHandler handler) override {
    if (handler) {
      handler(RuntimeModuleEvent{"runtime.module.ping", name_, "ping", 0,
                                 loom::runtime::RuntimeError{}, false});
    }
  }

 private:
  loom::brain::Brain& brain_;
  std::string name_;
  bool ok_ = false;
};

class SchedulerModule final : public RunnableModule {
 public:
  explicit SchedulerModule(loom::schedule::Scheduler& scheduler)
      : scheduler_(scheduler), name_("Scheduler") {
    name = name_.c_str();
  }

  InitResult Init(ApplicationRuntime&, void*) override {
    scheduler_.recover();
    ok_ = true;
    return {true, "", ""};
  }

  CloseResult Close(ApplicationRuntime&) override {
    ok_ = true;
    return {true, "", ""};
  }

  RuntimeHealth Health() override {
    return {ok_, "", ok_ ? "" : "stopped", ok_ ? "healthy" : "failed"};
  }

  void Subscribe(RuntimeModuleEventHandler handler) override {
    if (handler) {
      handler(RuntimeModuleEvent{"runtime.module.ping", name_, "ping", 0,
                                 loom::runtime::RuntimeError{}, false});
    }
  }

 private:
  loom::schedule::Scheduler& scheduler_;
  std::string name_;
  bool ok_ = false;
};

}  // namespace

struct SessionRuntime::Impl {
  std::unique_ptr<loom::platform::EventStore> events;
  std::unique_ptr<loom::platform::QuestionStore> questions;
  std::unique_ptr<loom::object::ObjectStore> objects;
  std::unique_ptr<loom::task::TaskStore> tasks;
  std::unique_ptr<loom::interaction::OperationEngine> operations;
  std::unique_ptr<loom::platform::ModelGateway> model_gateway;
  std::unique_ptr<loom::brain::StateCollector> collector;
  std::unique_ptr<loom::brain::Brain> brain;
  std::unique_ptr<loom::schedule::Scheduler> scheduler;
  std::unique_ptr<EventStoreModule> event_module;
  std::unique_ptr<QuestionStoreModule> question_module;
  std::unique_ptr<ObjectStoreModule> object_module;
  std::unique_ptr<TaskStoreModule> task_module;
  std::unique_ptr<OperationEngineModule> operation_module;
  std::unique_ptr<BrainModule> brain_module;
  std::unique_ptr<SchedulerModule> scheduler_module;
  std::unique_ptr<ApplicationRuntime> runtime;
};

SessionRuntime::SessionRuntime() : impl_(std::make_unique<Impl>()) {}

SessionRuntime::~SessionRuntime() { stop(); }

bool SessionRuntime::start(const std::string& state_dir, std::string* error) {
  stop();
  last_error_.clear();
  std::error_code ec;
  std::filesystem::create_directories(state_dir, ec);
  if (ec) {
    last_error_ = "cannot create state dir: " + ec.message();
    if (error) *error = last_error_;
    return false;
  }

  impl_->events = std::make_unique<loom::platform::EventStore>();
  impl_->questions = std::make_unique<loom::platform::QuestionStore>();
  impl_->objects = std::make_unique<loom::object::ObjectStore>();
  impl_->tasks = std::make_unique<loom::task::TaskStore>();
  impl_->operations = std::make_unique<loom::interaction::OperationEngine>();
  const char* model_url = std::getenv("LOOM_MODEL_URL");
  if (model_url != nullptr && model_url[0] != '\0') {
    impl_->model_gateway = std::make_unique<loom::platform::ModelGateway>();
    impl_->model_gateway->configure(model_url);
  }
  impl_->collector = std::make_unique<loom::brain::StateCollector>();
  impl_->brain = std::make_unique<loom::brain::Brain>(
      impl_->events.get(), impl_->questions.get(), impl_->tasks.get(),
      impl_->model_gateway.get(), impl_->operations.get(),
      impl_->collector.get());
  impl_->scheduler = std::make_unique<loom::schedule::Scheduler>(
      *impl_->tasks, 4, impl_->events.get());

  loom::interaction::OperationHandler open_handler;
  open_handler.operation_type = "open";
  open_handler.action = [](const loom::interaction::Operation& op) {
    return loom::interaction::OperationResult::accepted(op, "proposal prepared");
  };
  impl_->operations->register_operation(open_handler);
  for (const char* verb : {"search", "show", "load"}) {
    loom::interaction::OperationHandler handler;
    handler.operation_type = verb;
    handler.action = [](const loom::interaction::Operation& op) {
      return loom::interaction::OperationResult::accepted(op,
                                                          "proposal prepared");
    };
    impl_->operations->register_operation(handler);
  }

  impl_->event_module = std::make_unique<EventStoreModule>(*impl_->events);
  impl_->event_module->set_path(state_dir + "/loom-events.db");
  impl_->question_module =
      std::make_unique<QuestionStoreModule>(*impl_->questions);
  impl_->question_module->set_path(state_dir + "/loom-questions.db");
  impl_->object_module = std::make_unique<ObjectStoreModule>(*impl_->objects);
  impl_->object_module->set_path(state_dir + "/loom-objects.db");
  impl_->task_module =
      std::make_unique<TaskStoreModule>(*impl_->tasks, *impl_->events);
  impl_->task_module->set_path(state_dir + "/loom-tasks.db");
  impl_->operation_module =
      std::make_unique<OperationEngineModule>(*impl_->operations);
  impl_->brain_module = std::make_unique<BrainModule>(*impl_->brain);
  impl_->scheduler_module =
      std::make_unique<SchedulerModule>(*impl_->scheduler);

  loom::runtime::RuntimeConfig config;
  auto add = [this](RunnableModule* module) {
    return [this, module](RunnableModule*& out,
                          std::vector<RunnableModule*>& created) {
      out = module;
      created.push_back(module);
      return true;
    };
  };
  config.module_registrars.push_back(add(impl_->event_module.get()));
  config.module_registrars.push_back(add(impl_->question_module.get()));
  config.module_registrars.push_back(add(impl_->object_module.get()));
  config.module_registrars.push_back(add(impl_->task_module.get()));
  config.module_registrars.push_back(add(impl_->operation_module.get()));
  config.module_registrars.push_back(add(impl_->brain_module.get()));
  config.module_registrars.push_back(add(impl_->scheduler_module.get()));
  impl_->runtime = std::make_unique<ApplicationRuntime>(config);
  impl_->events->set_event_bus(&impl_->runtime->event_bus());
  impl_->collector->subscribe(impl_->runtime->event_bus());
  const bool runtime_ok = impl_->runtime->start();
  const auto state = impl_->runtime->state();
  const bool core_ok =
      state.modules.at("EventStore").ok &&
      state.modules.at("QuestionStore").ok &&
      state.modules.at("ObjectStore").ok &&
      state.modules.at("TaskStore").ok &&
      state.modules.at("OperationEngine").ok &&
      state.modules.at("Brain").ok &&
      state.modules.at("Scheduler").ok;
  if (!core_ok) {
    last_error_ = "core session modules failed to initialize";
    if (error) *error = last_error_;
    stop();
    return false;
  }
  started_ = true;
  if (!runtime_ok) {
    last_error_ = "one or more optional modules failed; session continues";
  }
  return true;
}

void SessionRuntime::stop() {
  if (impl_ != nullptr && impl_->runtime != nullptr) {
    impl_->runtime->stop();
  }
  started_ = false;
}

loom::platform::EventStore* SessionRuntime::events() const {
  return impl_ != nullptr ? impl_->events.get() : nullptr;
}

loom::platform::QuestionStore* SessionRuntime::questions() const {
  return impl_ != nullptr ? impl_->questions.get() : nullptr;
}

loom::object::ObjectStore* SessionRuntime::objects() const {
  return impl_ != nullptr ? impl_->objects.get() : nullptr;
}

loom::task::TaskStore* SessionRuntime::tasks() const {
  return impl_ != nullptr ? impl_->tasks.get() : nullptr;
}

loom::interaction::OperationEngine* SessionRuntime::operations() const {
  return impl_ != nullptr ? impl_->operations.get() : nullptr;
}

loom::brain::Brain* SessionRuntime::brain() const {
  return impl_ != nullptr ? impl_->brain.get() : nullptr;
}

loom::schedule::Scheduler* SessionRuntime::scheduler() const {
  return impl_ != nullptr ? impl_->scheduler.get() : nullptr;
}

loom::brain::StateCollector* SessionRuntime::collector() const {
  return impl_ != nullptr ? impl_->collector.get() : nullptr;
}

loom::runtime::ApplicationRuntime& SessionRuntime::runtime() {
  return *impl_->runtime;
}

loom::runtime::RuntimeStateSnapshot SessionRuntime::state() const {
  if (impl_ == nullptr || impl_->runtime == nullptr) {
    return {};
  }
  return impl_->runtime->state();
}

loom::runtime::RuntimeHealth SessionRuntime::health() const {
  if (impl_ == nullptr || impl_->runtime == nullptr || !started_) {
    return {false, "", "session not started", "stopped"};
  }
  const auto snapshot = impl_->runtime->state();
  const char* core[] = {"EventStore", "QuestionStore", "ObjectStore",
                        "TaskStore", "OperationEngine", "Brain", "Scheduler"};
  for (const char* name : core) {
    const auto it = snapshot.modules.find(name);
    if (it == snapshot.modules.end() || !it->second.ok) {
      return {false, "", std::string(name) + " unavailable", "failed"};
    }
  }
  return {true, "", "", "healthy"};
}

std::string SessionRuntime::model_status() const {
  if (impl_ == nullptr || impl_->brain == nullptr) {
    return "disabled";
  }
  return impl_->brain->model_status();
}

}  // namespace loom::desktop
