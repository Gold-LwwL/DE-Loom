#include "loom/desktop/desktop.h"
#include "loom/desktop/session_runtime.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace {

bool has_display() {
  const char* display = std::getenv("DISPLAY");
  return display != nullptr && display[0] != '\0';
}

bool task_completed(loom::task::TaskStore* tasks, const std::string& id) {
  loom::task::Task task;
  return tasks != nullptr && tasks->load_task(id, task) &&
         task.state == loom::task::TaskState::Completed;
}

}  // namespace

int main() {
  if (!has_display()) {
    std::printf("test_desktop_e2e: SKIP (no DISPLAY)\n");
    return 0;
  }

  const std::string dir = "/tmp/loom-desktop-e2e";
  std::filesystem::remove_all(dir);

  loom::desktop::SessionRuntime session;
  std::string error;
  if (!session.start(dir, &error)) {
    std::printf("test_desktop_e2e: session start failed: %s\n",
                error.c_str());
    return 1;
  }

  {
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-desktop-e2e";
    config.log_dir = dir;
    loom::desktop::LoomDesktop desktop(config);
    desktop.set_event_store(session.events());
    desktop.set_content_stores(session.objects(), session.tasks());
    desktop.set_task_services(session.brain(), session.scheduler(),
                              session.operations(), session.questions());
    desktop.set_workspace_root("/tmp");
    desktop.create_layout();
    desktop.init_graphics();

    desktop.execute_command("request open task t1");
    std::vector<loom::task::Task> tasks = session.tasks()->load_all();
    if (tasks.empty()) {
      std::printf("test_desktop_e2e: request did not create a task\n");
      return 1;
    }
    const std::string task_id = tasks.front().task_id;
    desktop.execute_command("approve " + task_id);
    desktop.execute_command("run");

    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(5);
    while (!task_completed(session.tasks(), task_id) &&
           std::chrono::steady_clock::now() < deadline) {
      desktop.pump_until_close(200);
    }
    if (!task_completed(session.tasks(), task_id)) {
      std::printf("test_desktop_e2e: task did not complete\n");
      return 1;
    }

    std::vector<loom::platform::EventEnvelope> events;
    session.events()->load_events(100, events);
    bool has_request = false;
    bool has_proposal = false;
    bool has_completed = false;
    for (const auto& event : events) {
      has_request = has_request || event.event_type == "desktop.request";
      has_proposal = has_proposal || event.event_type == "brain.task.proposed";
      has_completed = has_completed || event.event_type == "scheduler.completed";
    }
    if (!has_request || !has_proposal || !has_completed) {
      std::printf("test_desktop_e2e: lifecycle events missing\n");
      return 1;
    }

    const char* hold_ms = std::getenv("LOOM_E2E_HOLD_MS");
    if (hold_ms != nullptr && hold_ms[0] != '\0') {
      desktop.pump_until_close(std::atoi(hold_ms));
    }
  }

  session.stop();
  std::printf("desktop_e2e_test OK\n");
  return 0;
}
