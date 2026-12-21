// TASK2: command registry + application lifecycle persistence test.
// Requires a real X display (xterm is launched and embedded).
#include "loom/desktop/desktop.h"
#include "loom/desktop/session_runtime.h"

#include <X11/Xlib.h>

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

bool has_command(const std::vector<std::string>& names, const std::string& name) {
  for (const std::string& value : names) {
    if (value == name) {
      return true;
    }
  }
  return false;
}

bool has_lifecycle_event(loom::platform::EventStore* store, const std::string& kind,
                         const std::string& activity_id) {
  std::vector<loom::platform::EventEnvelope> events;
  store->load_events(200, events);
  for (const auto& event : events) {
    if (event.event_type == "app.lifecycle" &&
        event.payload.find(kind) == 0 &&
        event.payload.find("activity_id=" + activity_id) != std::string::npos) {
      return true;
    }
  }
  return false;
}

}  // namespace

int main() {
  if (!has_display()) {
    std::printf("test_app_lifecycle: SKIP (no DISPLAY)\n");
    return 0;
  }

  const std::string dir = "/tmp/loom-app-lifecycle";
  std::filesystem::remove_all(dir);

  loom::desktop::SessionRuntime session;
  std::string error;
  if (!session.start(dir, &error)) {
    std::printf("test_app_lifecycle: session start failed: %s\n",
                error.c_str());
    return 1;
  }

  std::string activity_id;
  {
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-app-lifecycle";
    config.log_dir = dir;
    loom::desktop::LoomDesktop desktop(config);
    desktop.set_event_store(session.events());
    desktop.set_content_stores(session.objects(), session.tasks());
    desktop.set_task_services(session.brain(), session.scheduler(),
                              session.operations(), session.questions());
    desktop.create_layout();

    // Unified command registry: names and help come from one source.
    const auto names = desktop.command_names();
    if (!has_command(names, "app") || !has_command(names, "timeline") ||
        !has_command(names, "box") || !has_command(names, "help")) {
      std::printf("test_app_lifecycle: command registry incomplete\n");
      return 1;
    }
    const std::string app_help = desktop.command_help_text("app");
    if (app_help.find("app[<名称>]") == std::string::npos ||
        app_help.find("子命令") == std::string::npos) {
      std::printf("test_app_lifecycle: command help incomplete\n");
      return 1;
    }
    const std::string timeline_help = desktop.command_help_text("timeline");
    if (timeline_help.find("now") == std::string::npos) {
      std::printf("test_app_lifecycle: timeline help missing now\n");
      return 1;
    }
    const auto app_candidates = desktop.command_completions("ap");
    if (!has_command(app_candidates, "app") ||
        !has_command(app_candidates, "apps") ||
        !has_command(app_candidates, "approve")) {
      std::printf("test_app_lifecycle: command completion incomplete\n");
      return 1;
    }
    const auto app_arg_candidates = desktop.command_completions("app ");
    if (!has_command(app_arg_candidates, "xterm") ||
        !has_command(app_arg_candidates, "vim")) {
      std::printf("test_app_lifecycle: app completion incomplete\n");
      return 1;
    }
    const auto timeline_candidates = desktop.command_completions("timeline ");
    if (!has_command(timeline_candidates, "replay") ||
        !has_command(timeline_candidates, "now")) {
      std::printf("test_app_lifecycle: timeline completion incomplete\n");
      return 1;
    }

    // Launch a real application and wait for its lifecycle interval.
    desktop.exec_command("app xterm");
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(8);
    while (desktop.app_runs().empty() &&
           std::chrono::steady_clock::now() < deadline) {
      desktop.pump_until_close(100);
    }
    if (desktop.app_runs().empty()) {
      std::printf("test_app_lifecycle: app run not created\n");
      return 1;
    }
    activity_id = desktop.app_runs().front().activity_id;
    if (activity_id.empty() ||
        desktop.app_runs().front().start_ms <= 0 ||
        desktop.app_runs().front().status != "Running") {
      std::printf("test_app_lifecycle: bad start record\n");
      return 1;
    }
    if (!has_lifecycle_event(session.events(), "start", activity_id)) {
      std::printf("test_app_lifecycle: start event missing\n");
      return 1;
    }

    // Close it and verify the interval is completed and persisted.
    desktop.exec_command("app close");
    const auto close_deadline = std::chrono::steady_clock::now() +
                                std::chrono::seconds(5);
    while (desktop.app_runs().front().end_ms == 0 &&
           std::chrono::steady_clock::now() < close_deadline) {
      desktop.pump_until_close(100);
    }
    if (desktop.app_runs().front().end_ms <= desktop.app_runs().front().start_ms) {
      std::printf("test_app_lifecycle: end time not recorded\n");
      return 1;
    }
    if (desktop.app_runs().front().status != "Exited") {
      std::printf("test_app_lifecycle: status not Exited\n");
      return 1;
    }
    if (!has_lifecycle_event(session.events(), "end", activity_id)) {
      std::printf("test_app_lifecycle: end event missing\n");
      return 1;
    }
  }

  // Restart recovery: a fresh desktop must restore the persisted interval.
  {
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-app-lifecycle-2";
    config.log_dir = dir;
    loom::desktop::LoomDesktop desktop(config);
    desktop.set_event_store(session.events());
    desktop.set_content_stores(session.objects(), session.tasks());
    desktop.set_task_services(session.brain(), session.scheduler(),
                              session.operations(), session.questions());
    desktop.create_layout();
    if (desktop.app_runs().empty()) {
      std::printf("test_app_lifecycle: history not restored\n");
      return 1;
    }
    bool found = false;
    for (const auto& run : desktop.app_runs()) {
      if (run.activity_id == activity_id && run.end_ms > run.start_ms) {
        found = true;
        break;
      }
    }
    if (!found) {
      std::printf("test_app_lifecycle: restored interval mismatch\n");
      return 1;
    }
  }

  session.stop();
  std::printf("app_lifecycle_test OK\n");
  return 0;
}
