// P8.7 test E: automated desktop restart recovery.
// Covers normal close, abnormal exit and repeated launches across a restart.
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

bool wait_for_run(loom::desktop::LoomDesktop& desktop, std::size_t expected) {
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(8);
  while (desktop.app_runs().size() < expected &&
         std::chrono::steady_clock::now() < deadline) {
    desktop.pump_until_close(100);
  }
  return desktop.app_runs().size() >= expected;
}

bool wait_for_end(loom::desktop::LoomDesktop& desktop, std::size_t index) {
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(8);
  while (index < desktop.app_runs().size() &&
         desktop.app_runs()[index].end_ms == 0 &&
         std::chrono::steady_clock::now() < deadline) {
    desktop.pump_until_close(100);
  }
  return index < desktop.app_runs().size() &&
         desktop.app_runs()[index].end_ms > 0;
}

}  // namespace

int main() {
  if (!has_display()) {
    std::printf("test_recovery: SKIP (no DISPLAY)\n");
    return 0;
  }

  const std::string dir = "/tmp/loom-recovery";
  std::filesystem::remove_all(dir);

  // Phase 1: launch xterm, close it cleanly, then stop the session.
  std::string normal_id;
  {
    loom::desktop::SessionRuntime session;
    std::string error;
    if (!session.start(dir, &error)) {
      std::printf("test_recovery: session start failed: %s\n",
                  error.c_str());
      return 1;
    }
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-recovery";
    config.log_dir = dir;
    loom::desktop::LoomDesktop desktop(config);
    desktop.set_event_store(session.events());
    desktop.set_content_stores(session.objects(), session.tasks());
    desktop.set_task_services(session.brain(), session.scheduler(),
                              session.operations(), session.questions());
    desktop.create_layout();

    desktop.exec_command("app xterm");
    if (!wait_for_run(desktop, 1)) {
      std::printf("test_recovery: app run not created\n");
      return 1;
    }
    normal_id = desktop.app_runs().front().activity_id;
    desktop.exec_command("app close");
    if (!wait_for_end(desktop, 0)) {
      std::printf("test_recovery: app did not close\n");
      return 1;
    }
    session.stop();
  }

  // Phase 2: restart and verify the closed interval is restored as Exited.
  {
    loom::desktop::SessionRuntime session;
    std::string error;
    if (!session.start(dir, &error)) {
      std::printf("test_recovery: restart session failed: %s\n",
                  error.c_str());
      return 1;
    }
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-recovery-2";
    config.log_dir = dir;
    loom::desktop::LoomDesktop desktop(config);
    desktop.set_event_store(session.events());
    desktop.set_content_stores(session.objects(), session.tasks());
    desktop.set_task_services(session.brain(), session.scheduler(),
                              session.operations(), session.questions());
    desktop.create_layout();

    bool found = false;
    for (const auto& run : desktop.app_runs()) {
      if (run.activity_id == normal_id && run.end_ms > run.start_ms &&
          run.status == "Exited") {
        found = true;
        break;
      }
    }
    if (!found) {
      std::printf("test_recovery: normal interval not restored as Exited\n");
      return 1;
    }
    session.stop();
  }

  // Phase 3: launch xterm, kill it abruptly, then stop the session.
  std::string crash_id;
  {
    loom::desktop::SessionRuntime session;
    std::string error;
    if (!session.start(dir, &error)) {
      std::printf("test_recovery: crash session failed: %s\n",
                  error.c_str());
      return 1;
    }
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-recovery-3";
    config.log_dir = dir;
    loom::desktop::LoomDesktop desktop(config);
    desktop.set_event_store(session.events());
    desktop.set_content_stores(session.objects(), session.tasks());
    desktop.set_task_services(session.brain(), session.scheduler(),
                              session.operations(), session.questions());
    desktop.create_layout();

    desktop.exec_command("app xterm");
    if (!wait_for_run(desktop, 2)) {
      std::printf("test_recovery: crash app run not created\n");
      return 1;
    }
    const pid_t pid = desktop.app_runs().back().pid;
    crash_id = desktop.app_runs().back().activity_id;
    if (pid <= 0) {
      std::printf("test_recovery: bad pid\n");
      return 1;
    }
    ::kill(pid, SIGKILL);
    if (!wait_for_end(desktop, desktop.app_runs().size() - 1)) {
      std::printf("test_recovery: crash interval not closed\n");
      return 1;
    }
    session.stop();
  }

  // Phase 4: restart and verify the crashed interval is restored as Crashed.
  {
    loom::desktop::SessionRuntime session;
    std::string error;
    if (!session.start(dir, &error)) {
      std::printf("test_recovery: crash restart failed: %s\n",
                  error.c_str());
      return 1;
    }
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-recovery-4";
    config.log_dir = dir;
    loom::desktop::LoomDesktop desktop(config);
    desktop.set_event_store(session.events());
    desktop.set_content_stores(session.objects(), session.tasks());
    desktop.set_task_services(session.brain(), session.scheduler(),
                              session.operations(), session.questions());
    desktop.create_layout();

    bool found = false;
    for (const auto& run : desktop.app_runs()) {
      if (run.activity_id == crash_id && run.end_ms > run.start_ms &&
          run.status == "Crashed") {
        found = true;
        break;
      }
    }
    if (!found) {
      std::printf("test_recovery: crash interval not restored as Crashed\n");
      return 1;
    }
    session.stop();
  }

  // Phase 5: two independent launches, both closed, then restart.
  std::vector<std::string> repeat_ids;
  {
    loom::desktop::SessionRuntime session;
    std::string error;
    if (!session.start(dir, &error)) {
      std::printf("test_recovery: repeat session failed: %s\n",
                  error.c_str());
      return 1;
    }
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-recovery-5";
    config.log_dir = dir;
    loom::desktop::LoomDesktop desktop(config);
    desktop.set_event_store(session.events());
    desktop.set_content_stores(session.objects(), session.tasks());
    desktop.set_task_services(session.brain(), session.scheduler(),
                              session.operations(), session.questions());
    desktop.create_layout();

    for (int i = 0; i < 2; ++i) {
      const std::size_t before = desktop.app_runs().size();
      desktop.exec_command("app xterm");
      if (!wait_for_run(desktop, before + 1)) {
        std::printf("test_recovery: repeat app run not created\n");
        return 1;
      }
      repeat_ids.push_back(desktop.app_runs().back().activity_id);
      desktop.exec_command("app close");
      if (!wait_for_end(desktop, desktop.app_runs().size() - 1)) {
        std::printf("test_recovery: repeat app did not close\n");
        return 1;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    session.stop();
  }

  // Phase 6: restart and verify both repeat intervals are restored.
  {
    loom::desktop::SessionRuntime session;
    std::string error;
    if (!session.start(dir, &error)) {
      std::printf("test_recovery: repeat restart failed: %s\n",
                  error.c_str());
      return 1;
    }
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-recovery-6";
    config.log_dir = dir;
    loom::desktop::LoomDesktop desktop(config);
    desktop.set_event_store(session.events());
    desktop.set_content_stores(session.objects(), session.tasks());
    desktop.set_task_services(session.brain(), session.scheduler(),
                              session.operations(), session.questions());
    desktop.create_layout();

    for (const std::string& id : repeat_ids) {
      bool found = false;
      for (const auto& run : desktop.app_runs()) {
        if (run.activity_id == id && run.end_ms > run.start_ms) {
          found = true;
          break;
        }
      }
      if (!found) {
        std::printf("test_recovery: repeat interval %s not restored\n",
                    id.c_str());
        return 1;
      }
    }
    session.stop();
  }

  std::printf("recovery_test OK\n");
  return 0;
}
