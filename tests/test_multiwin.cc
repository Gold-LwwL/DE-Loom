// TASK2: window-level multi-instance. A single process that maps several
// top-level windows must produce one activity interval per window.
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

}  // namespace

int main(int argc, char** argv) {
  if (!has_display()) {
    std::printf("test_multiwin: SKIP (no DISPLAY)\n");
    return 0;
  }

  // The multi-window helper is built next to this test binary.
  std::string tool = "multiwin_tool";
  if (argc > 1) {
    tool = argv[1];
  } else {
    const std::filesystem::path self(argv[0]);
    const std::filesystem::path candidate =
        self.parent_path() / "multiwin_tool";
    if (std::filesystem::exists(candidate)) {
      tool = candidate.string();
    }
  }

  const std::string dir = "/tmp/loom-multiwin";
  std::filesystem::remove_all(dir);

  loom::desktop::SessionRuntime session;
  std::string error;
  if (!session.start(dir, &error)) {
    std::printf("test_multiwin: session start failed: %s\n", error.c_str());
    return 1;
  }

  loom::desktop::DesktopConfig config;
  config.display_name = "loom-multiwin";
  config.log_dir = dir;
  loom::desktop::LoomDesktop desktop(config);
  desktop.set_event_store(session.events());
  desktop.set_content_stores(session.objects(), session.tasks());
  desktop.set_task_services(session.brain(), session.scheduler(),
                            session.operations(), session.questions());
  desktop.create_layout();

  // Launch the multi-window helper through a launch box (same path as the UI).
  desktop.exec_command("box multiwin create");
  desktop.exec_command("box multiwin cmd " + tool);
  desktop.exec_command("box multiwin run");

  // Pump the event loop so poll_embedded_windows() can pick up the second
  // top-level window mapped by the same PID.
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(8);
  while (std::chrono::steady_clock::now() < deadline) {
    desktop.pump_until_close(100);
    if (desktop.app_runs().size() >= 2) {
      break;
    }
  }

  if (desktop.app_runs().size() < 2) {
    std::printf("test_multiwin: expected >=2 app runs, got %zu\n",
                desktop.app_runs().size());
    session.stop();
    return 1;
  }

  // Both intervals must share the same PID but carry distinct window ids.
  const auto& first = desktop.app_runs()[0];
  const auto& second = desktop.app_runs()[1];
  if (first.pid != second.pid || first.window_id == second.window_id) {
    std::printf("test_multiwin: window-level intervals not distinct\n");
    session.stop();
    return 1;
  }

  session.stop();
  std::printf("multiwin_test OK\n");
  return 0;
}
