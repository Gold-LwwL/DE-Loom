#include "loom/brain/brain.h"
#include "loom/brain/state_collector.h"
#include "loom/integration/application_registry.h"
#include "loom/interaction/operation.h"
#include "loom/platform/event_bus.h"
#include "loom/platform/event_store.h"
#include "loom/platform/question_store.h"
#include "loom/schedule/builtin_workers.h"
#include "loom/schedule/scheduler.h"
#include "loom/schedule/worker_registry.h"
#include "loom/task/task.h"
#include "loom/task/task_store.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

class LambdaWorker final : public loom::schedule::Worker {
 public:
  LambdaWorker(std::string name, std::string output)
      : name_(std::move(name)), output_(std::move(output)) {}
  std::string name() const override { return name_; }
  loom::schedule::WorkerResult execute(
      loom::schedule::WorkerContext& context) override {
    if (context.cancelled.load()) {
      return {false, "", "cancelled", false};
    }
    return {true, output_, "", false};
  }

 private:
  std::string name_;
  std::string output_;
};

void approve(loom::task::TaskStore& tasks, const std::string& id) {
  assert(tasks.transition_task(id, loom::task::TaskState::Draft,
                               loom::task::TaskState::Validating, "test",
                               "test"));
  assert(tasks.transition_task(id, loom::task::TaskState::Validating,
                               loom::task::TaskState::Ready, "test", "test"));
  assert(tasks.transition_task(id, loom::task::TaskState::Ready,
                               loom::task::TaskState::Approved, "test", "test"));
}

bool has_event(const std::vector<loom::platform::EventEnvelope>& events,
               const std::string& type) {
  for (const auto& event : events) {
    if (event.event_type == type) return true;
  }
  return false;
}

void test_event_bus_and_collector() {
  loom::platform::EventBus bus;
  loom::brain::StateCollector collector;
  collector.subscribe(bus);
  loom::platform::EventEnvelope started;
  started.event_id = "app-started-1";
  started.event_type = "application.started";
  started.occurred_at_ms = 100;
  started.observed_at_ms = 100;
  started.source_id = "test";
  started.payload = "app=xterm status=Running";
  bus.publish(started);
  auto snapshot = collector.snapshot();
  assert(snapshot.total_events == 1);
  assert(snapshot.applications.at("xterm") == "Running");
  assert(snapshot.version == 1);

  loom::platform::EventEnvelope focus;
  focus.event_id = "focus-1";
  focus.event_type = "desktop.focus.changed";
  focus.occurred_at_ms = 101;
  focus.observed_at_ms = 101;
  focus.payload = "app=xterm";
  bus.publish(focus);
  snapshot = collector.snapshot();
  assert(snapshot.focus_app == "xterm");

  loom::platform::EventEnvelope worker_registered;
  worker_registered.event_id = "worker-registered-1";
  worker_registered.event_type = "scheduler.worker.registered";
  worker_registered.occurred_at_ms = 102;
  worker_registered.observed_at_ms = 102;
  worker_registered.payload = "execution_type=object_lookup";
  bus.publish(worker_registered);

  loom::platform::EventEnvelope worker_started;
  worker_started.event_id = "worker-started-1";
  worker_started.event_type = "worker.started";
  worker_started.occurred_at_ms = 103;
  worker_started.observed_at_ms = 103;
  worker_started.payload =
      "task_id=t1 worker=object_lookup execution_type=object_lookup";
  bus.publish(worker_started);

  loom::platform::EventEnvelope worker_completed;
  worker_completed.event_id = "worker-completed-1";
  worker_completed.event_type = "worker.completed";
  worker_completed.occurred_at_ms = 104;
  worker_completed.observed_at_ms = 104;
  worker_completed.payload =
      "task_id=t1 ok=1 worker=object_lookup execution_type=object_lookup "
      "output=done";
  bus.publish(worker_completed);

  loom::platform::EventEnvelope object_created;
  object_created.event_id = "object-created-1";
  object_created.event_type = "object.created";
  object_created.occurred_at_ms = 105;
  object_created.observed_at_ms = 105;
  object_created.payload = "object=README.md";
  bus.publish(object_created);

  loom::platform::EventEnvelope object_scanned;
  object_scanned.event_id = "object-scan-1";
  object_scanned.event_type = "object.scan.completed";
  object_scanned.occurred_at_ms = 106;
  object_scanned.observed_at_ms = 106;
  object_scanned.payload = "count=3";
  bus.publish(object_scanned);

  loom::platform::EventEnvelope monitor_changed;
  monitor_changed.event_id = "monitor-changed-1";
  monitor_changed.event_type = "desktop.monitor.changed";
  monitor_changed.occurred_at_ms = 107;
  monitor_changed.observed_at_ms = 107;
  monitor_changed.payload =
      "monitor=HDMI-1 width=1920 height=1080 primary=1 status=connected";
  bus.publish(monitor_changed);

  snapshot = collector.snapshot();
  assert(snapshot.workers.at("object_lookup").state == "completed");
  assert(snapshot.workers.at("object_lookup").completed == 1);
  assert(snapshot.workers.at("object_lookup").active == 0);
  assert(snapshot.objects.at("README.md") == "object.created");
  assert(snapshot.object_count == 3);
  assert(snapshot.object_index_state == "object.scan.completed");
  assert(snapshot.monitors.size() == 1);
  assert(snapshot.monitors.front().name == "HDMI-1");
  assert(snapshot.monitors.front().width == 1920);
  assert(snapshot.monitors.front().primary);

  collector.unsubscribe();
  bus.publish(focus);
  assert(collector.snapshot().total_events == 8);
  std::printf("p0_event_bus_collector: PASS\n");
}

void test_worker_registry() {
  loom::schedule::WorkerRegistry registry;
  loom::task::Task task;
  task.execution = "object_lookup";
  loom::schedule::ExecutionRequest request;
  request.execution_type = "object_lookup";
  const auto factory = [](const loom::schedule::ExecutionRequest&,
                          const loom::task::Task&) {
    return std::make_unique<LambdaWorker>("object_lookup", "object");
  };
  assert(registry.register_worker("object_lookup", factory,
                                  {"object_lookup", "object_lookup", "1.0",
                                   "object operations", {"query"}}));
  assert(!registry.register_worker("object_lookup", factory,
                                   {"object_lookup", "object_lookup", "1.0",
                                    "object operations", {"query"}}));
  assert(registry.has_worker("object_lookup"));
  assert(!registry.has_worker("missing"));
  auto worker = registry.create(request, task);
  assert(worker != nullptr);
  assert(worker->name() == "object_lookup");
  assert(registry.unregister_worker("object_lookup"));
  assert(!registry.has_worker("object_lookup"));
  std::printf("p0_worker_registry: PASS\n");
}

void test_scheduler_dispatch() {
  const std::string dir = "/tmp/loom-p0-scheduler";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  loom::platform::EventStore events;
  loom::task::TaskStore tasks;
  assert(events.open(dir + "/events.db"));
  assert(tasks.open(dir + "/tasks.db"));
  loom::schedule::Scheduler scheduler(tasks, 2, &events);

  scheduler.registry().register_worker(
      "object_lookup",
      [](const loom::schedule::ExecutionRequest&,
         const loom::task::Task&) {
        return std::make_unique<LambdaWorker>("object_lookup", "object-result");
      },
      {"object_lookup", "object_lookup", "1.0", "object", {"query"}});
  scheduler.registry().register_worker(
      "application_action",
      [](const loom::schedule::ExecutionRequest&,
         const loom::task::Task&) {
        return std::make_unique<LambdaWorker>("application_action",
                                              "application-result");
      },
      {"application_action", "application_action", "1.0", "application",
       {"launch"}});
  scheduler.registry().register_worker(
      "command_execution",
      [](const loom::schedule::ExecutionRequest&,
         const loom::task::Task&) {
        return std::make_unique<LambdaWorker>("command_execution",
                                              "command-result");
      },
      {"command_execution", "command_execution", "1.0", "command",
       {"execute"}});
  scheduler.registry().register_worker(
      "document_operation",
      [](const loom::schedule::ExecutionRequest&,
         const loom::task::Task&) {
        return std::make_unique<LambdaWorker>("document_operation",
                                              "document-result");
      },
      {"document_operation", "document_operation", "1.0", "document",
       {"read"}});

  const std::vector<std::string> types = {
      "object_lookup", "application_action", "command_execution",
      "document_operation"};
  std::vector<std::pair<std::string, std::string>> ids;
  for (const auto& type : types) {
    loom::task::Task task;
    task.task_id = tasks.next_task_id();
    task.identity = type;
    task.description = type;
    task.execution = type;
    task.state = loom::task::TaskState::Draft;
    const std::string id = tasks.create_task(task, "test");
    assert(!id.empty());
    approve(tasks, id);
    ids.emplace_back(type, id);
  }
  for (const auto& [type, id] : ids) {
    loom::schedule::ExecutionRequest request;
    request.task_id = id;
    request.execution_type = type;
    assert(scheduler.submit(request));
  }
  const auto report = scheduler.run_until_idle();
  assert(report.completed == 4);
  assert(report.remaining == 0);
  for (const auto& [type, id] : ids) {
    (void)type;
    loom::task::Task task;
    assert(tasks.load_task(id, task));
    assert(task.state == loom::task::TaskState::Completed);
  }
  std::vector<loom::platform::EventEnvelope> stored;
  events.load_events(100, stored);
  assert(has_event(stored, "scheduler.worker.registered"));
  assert(has_event(stored, "scheduler.completed"));
  std::printf("p0_scheduler_dispatch: PASS\n");
}

void test_application_registry() {
  const std::string dir = "/tmp/loom-p0-applications";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  loom::platform::EventStore events;
  assert(events.open(dir + "/events.db"));
  loom::integration::ApplicationRegistry registry;
  registry.set_event_store(&events);
  bool running = false;
  auto adapter = std::make_unique<loom::integration::CallbackApplicationAdapter>(
      "xterm",
      loom::integration::ApplicationCapability{
          "xterm", "1.0", {"launch", "close", "status"}},
      [&running](const loom::integration::ApplicationLaunchSpec&,
                 std::string*) {
        running = true;
        return true;
      },
      [&running](int, std::string*) {
        running = false;
        return true;
      },
      [](const std::string& action,
         const std::map<std::string, std::string>&, std::string*) {
        return action == "status";
      },
      [&running]() {
        return running ? loom::integration::ApplicationState::Running
                       : loom::integration::ApplicationState::Stopped;
      },
      []() { return static_cast<pid_t>(4242); },
      []() { return static_cast<uint64_t>(0x1234); });
  assert(registry.register_application("xterm", "XTerm", "xterm",
                                       std::move(adapter)));
  auto duplicate = std::make_unique<
      loom::integration::CallbackApplicationAdapter>(
      "xterm",
      loom::integration::ApplicationCapability{"xterm", "1.0", {}},
      [](const loom::integration::ApplicationLaunchSpec&, std::string*) {
        return true;
      },
      [](int, std::string*) { return true; },
      [](const std::string&, const std::map<std::string, std::string>&,
         std::string*) { return true; },
      []() { return loom::integration::ApplicationState::Stopped; },
      []() { return static_cast<pid_t>(0); },
      []() { return static_cast<uint64_t>(0); });
  assert(!registry.register_application("xterm", "XTerm", "xterm",
                                        std::move(duplicate)));
  std::string error;
  assert(registry.start("xterm", {}, &error));
  loom::integration::ApplicationRecord record;
  assert(registry.get("xterm", record));
  assert(record.state == loom::integration::ApplicationState::Running);
  assert(record.pid == 4242);
  assert(registry.perform("xterm", "status", {}, &error));
  assert(registry.stop("xterm", 1000, &error));
  assert(registry.get("xterm", record));
  assert(record.state == loom::integration::ApplicationState::Stopped);
  std::vector<loom::platform::EventEnvelope> stored;
  events.load_events(100, stored);
  assert(has_event(stored, "application.registered"));
  assert(has_event(stored, "application.started"));
  assert(has_event(stored, "application.ready"));
  assert(has_event(stored, "application.stopped"));
  std::printf("p0_application_registry: PASS\n");
}

void test_brain_classification() {
  const std::string dir = "/tmp/loom-p0-brain";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  loom::platform::EventStore events;
  loom::platform::QuestionStore questions;
  loom::task::TaskStore tasks;
  assert(events.open(dir + "/events.db"));
  assert(questions.open(dir + "/questions.db"));
  assert(tasks.open(dir + "/tasks.db"));
  loom::interaction::OperationEngine engine;
  loom::brain::StateCollector collector;
  loom::brain::Brain brain(&events, &questions, &tasks, nullptr, &engine,
                           &collector);

  const auto app = brain.submit_request("打开一个终端应用");
  assert(app.status == "proposed");
  loom::task::Task task;
  assert(tasks.load_task(app.task_id, task));
  assert(task.execution == "application_action");

  const auto command = brain.submit_request("检查当前磁盘空间");
  assert(command.status == "proposed");
  assert(tasks.load_task(command.task_id, task));
  assert(task.execution == "command_execution");

  const auto object = brain.submit_request("查找 README");
  assert(object.status == "proposed");
  assert(tasks.load_task(object.task_id, task));
  assert(task.execution == "object_lookup");

  const auto document = brain.submit_request("打开文件 README.md");
  assert(document.status == "proposed");
  assert(tasks.load_task(document.task_id, task));
  assert(task.execution == "document_operation");
  std::printf("p0_brain_classification: PASS\n");
}

}  // namespace

int main() {
  test_event_bus_and_collector();
  test_worker_registry();
  test_scheduler_dispatch();
  test_application_registry();
  test_brain_classification();
  return 0;
}
