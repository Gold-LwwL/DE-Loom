// TASK2 remaining: command history persistence + multi-monitor reconciliation.
#include "loom/desktop/desktop.h"
#include "loom/desktop/session_runtime.h"

#include <X11/Xlib.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {

bool has_display() {
  const char* display = std::getenv("DISPLAY");
  return display != nullptr && display[0] != '\0';
}

bool has_history(const std::vector<std::string>& history,
                 const std::string& value) {
  for (const std::string& entry : history) {
    if (entry == value) {
      return true;
    }
  }
  return false;
}

}  // namespace

int main() {
  if (!has_display()) {
    std::printf("test_persist: SKIP (no DISPLAY)\n");
    return 0;
  }

  const std::string dir = "/tmp/loom-persist";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const std::string profile = dir + "/profile.conf";

  // Phase 1: pre-seed a command_history file, then confirm a fresh desktop
  // restores it via set_profile_path().
  {
    std::ofstream seed(dir + "/command_history");
    seed << "status\n";
    seed << "timeline zoom in\n";
    seed.close();

    loom::desktop::SessionRuntime session;
    std::string error;
    if (!session.start(dir, &error)) {
      std::printf("test_persist: session start failed: %s\n", error.c_str());
      return 1;
    }
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-persist-1";
    config.log_dir = dir;
    loom::desktop::LoomDesktop desktop(config);
    desktop.set_event_store(session.events());
    desktop.set_content_stores(session.objects(), session.tasks());
    desktop.set_task_services(session.brain(), session.scheduler(),
                              session.operations(), session.questions());
    desktop.set_profile_path(profile);
    desktop.create_layout();

    if (!has_history(desktop.command_history(), "status")) {
      std::printf("test_persist: status not restored from history\n");
      return 1;
    }
    if (!has_history(desktop.command_history(), "timeline zoom in")) {
      std::printf("test_persist: timeline command not restored\n");
      return 1;
    }

    // Phase 2: multi-monitor reconciliation via the test hook.
    std::vector<loom::graphics::MonitorInfo> outputs;
    loom::graphics::MonitorInfo primary;
    primary.name = "DUMMY0";
    primary.x = 0;
    primary.y = 0;
    primary.w = 1920;
    primary.h = 1080;
    primary.primary = true;
    outputs.push_back(primary);
    desktop.simulate_display_change(outputs, true);

    const loom::x11::WindowGeometry geometry = desktop.main_window_geometry();
    if (geometry.width < 100 || geometry.height < 100) {
      std::printf("test_persist: display change did not resize main window\n");
      return 1;
    }
    session.stop();
  }

  std::printf("persist_test OK\n");
  return 0;
}
