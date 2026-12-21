// P8.7 test D: abnormal exit detection. A process killed abruptly must be
// marked Crashed, not left Running forever.
#include "loom/desktop/desktop.h"
#include "loom/desktop/session_runtime.h"

#include <X11/Xlib.h>
#include <signal.h>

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

}  // namespace

int main() {
  if (!has_display()) {
    std::printf("test_crash: SKIP (no DISPLAY)\n");
    return 0;
  }

  const std::string dir = "/tmp/loom-crash";
  std::filesystem::remove_all(dir);

  loom::desktop::SessionRuntime session;
  std::string error;
  if (!session.start(dir, &error)) {
    std::printf("test_crash: session start failed: %s\n", error.c_str());
    return 1;
  }

  loom::desktop::DesktopConfig config;
  config.display_name = "loom-crash";
  config.log_dir = dir;
  loom::desktop::LoomDesktop desktop(config);
  desktop.set_event_store(session.events());
  desktop.set_content_stores(session.objects(), session.tasks());
  desktop.set_task_services(session.brain(), session.scheduler(),
                            session.operations(), session.questions());
  desktop.create_layout();

  desktop.exec_command("app xterm");
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(8);
  while (desktop.app_runs().empty() &&
         std::chrono::steady_clock::now() < deadline) {
    desktop.pump_until_close(100);
  }
  if (desktop.app_runs().empty()) {
    std::printf("test_crash: app run not created\n");
    return 1;
  }
  const pid_t pid = desktop.app_runs().front().pid;
  const std::string activity_id = desktop.app_runs().front().activity_id;
  if (pid <= 0 || activity_id.empty()) {
    std::printf("test_crash: bad run record\n");
    return 1;
  }

  // Kill the process abruptly (no WM_DELETE_WINDOW, no clean exit).
  ::kill(pid, SIGKILL);

  const auto crash_deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(8);
  while (std::chrono::steady_clock::now() < crash_deadline) {
    desktop.pump_until_close(50);
    if (desktop.app_runs().front().end_ms != 0) {
      break;
    }
  }
  if (desktop.app_runs().front().end_ms == 0) {
    std::printf("test_crash: crash not detected\n");
    return 1;
  }
  if (desktop.app_runs().front().status != "Crashed") {
    std::printf("test_crash: status not Crashed, got %s\n",
                desktop.app_runs().front().status.c_str());
    return 1;
  }
  if (desktop.app_runs().front().exit_reason.empty()) {
    std::printf("test_crash: exit reason missing\n");
    return 1;
  }

  session.stop();
  std::printf("crash_test OK\n");
  return 0;
}
