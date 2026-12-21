// P8.3/P8.5: timeline data model, repeated launches and interval selection.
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

bool wait_for_runs(loom::desktop::LoomDesktop& desktop, std::size_t count,
                   int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(timeout_ms);
  while (desktop.app_runs().size() < count &&
         std::chrono::steady_clock::now() < deadline) {
    desktop.pump_until_close(50);
  }
  return desktop.app_runs().size() >= count;
}

bool wait_for_end(loom::desktop::LoomDesktop& desktop, int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    bool any_open = false;
    for (const auto& run : desktop.app_runs()) {
      if (run.end_ms == 0) {
        any_open = true;
        break;
      }
    }
    if (!any_open) {
      return true;
    }
    desktop.pump_until_close(50);
  }
  return false;
}

}  // namespace

int main() {
  if (!has_display()) {
    std::printf("test_timeline: SKIP (no DISPLAY)\n");
    return 0;
  }

  const std::string dir = "/tmp/loom-timeline";
  std::filesystem::remove_all(dir);

  loom::desktop::SessionRuntime session;
  std::string error;
  if (!session.start(dir, &error)) {
    std::printf("test_timeline: session start failed: %s\n", error.c_str());
    return 1;
  }

  loom::desktop::DesktopConfig config;
  config.display_name = "loom-timeline";
  config.log_dir = dir;
  loom::desktop::LoomDesktop desktop(config);
  desktop.set_event_store(session.events());
  desktop.set_content_stores(session.objects(), session.tasks());
  desktop.set_task_services(session.brain(), session.scheduler(),
                            session.operations(), session.questions());
  desktop.create_layout();

  // Launch #1.
  desktop.exec_command("app xterm");
  if (!wait_for_runs(desktop, 1, 8000)) {
    std::printf("test_timeline: first run not created\n");
    return 1;
  }
  const std::string first_id = desktop.app_runs().front().activity_id;
  // The open interval must have end_ms == 0.
  if (desktop.app_runs().front().end_ms != 0) {
    std::printf("test_timeline: open interval not open\n");
    return 1;
  }
  desktop.exec_command("app close");
  if (!wait_for_end(desktop, 5000)) {
    std::printf("test_timeline: first run not closed\n");
    return 1;
  }

  // Launch #2: must produce a second, independent interval.
  desktop.exec_command("app xterm");
  if (!wait_for_runs(desktop, 2, 8000)) {
    std::printf("test_timeline: second run not created\n");
    return 1;
  }
  if (desktop.app_runs().size() != 2) {
    std::printf("test_timeline: expected 2 runs, got %zu\n",
                desktop.app_runs().size());
    return 1;
  }
  const std::string second_id = desktop.app_runs().back().activity_id;
  if (first_id == second_id) {
    std::printf("test_timeline: repeated launch merged into one interval\n");
    return 1;
  }
  if (desktop.app_runs().back().end_ms != 0) {
    std::printf("test_timeline: second open interval not open\n");
    return 1;
  }
  desktop.exec_command("app close");
  if (!wait_for_end(desktop, 5000)) {
    std::printf("test_timeline: second run not closed\n");
    return 1;
  }

  // Launch #3: a different application must get its own track.
  desktop.exec_command("app vim");
  if (!wait_for_runs(desktop, 3, 8000)) {
    std::printf("test_timeline: vim run not created\n");
    return 1;
  }
  desktop.exec_command("app close");
  if (!wait_for_end(desktop, 5000)) {
    std::printf("test_timeline: vim run not closed\n");
    return 1;
  }

  // Timeline model: intervals, tracks, viewport.
  const auto intervals = desktop.timeline_intervals();
  if (intervals.size() != 3) {
    std::printf("test_timeline: expected 3 intervals, got %zu\n",
                intervals.size());
    return 1;
  }
  for (const auto& interval : intervals) {
    if (interval.source_type != "app" || interval.start_ms <= 0 ||
        interval.end_ms <= interval.start_ms) {
      std::printf("test_timeline: bad interval projection\n");
      return 1;
    }
  }
  const auto tracks = desktop.timeline_tracks();
  if (tracks.empty() || tracks.front().track_id != "main") {
    std::printf("test_timeline: main track missing\n");
    return 1;
  }
  bool has_xterm_track = false;
  bool has_vim_track = false;
  for (const auto& track : tracks) {
    if (track.type == "app" && track.track_id == "xterm") {
      has_xterm_track = true;
    }
    if (track.type == "app" && track.track_id == "vim") {
      has_vim_track = true;
    }
  }
  if (!has_xterm_track || !has_vim_track) {
    std::printf("test_timeline: app track missing\n");
    return 1;
  }
  const auto viewport = desktop.timeline_viewport();
  if (viewport.end_ms <= viewport.start_ms || viewport.zoom <= 0.0) {
    std::printf("test_timeline: bad viewport\n");
    return 1;
  }

  // P8.5: current-time locator.
  desktop.exec_command("timeline pan left 3600");
  desktop.pump_until_close(50);
  desktop.exec_command("timeline now");
  desktop.pump_until_close(50);
  const auto now_viewport = desktop.timeline_viewport();
  const int64_t wall_now =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count();
  const int64_t center_ms =
      now_viewport.start_ms + (now_viewport.end_ms - now_viewport.start_ms) / 2;
  std::printf("timeline now: start=%lld end=%lld center=%lld now=%lld\n",
              static_cast<long long>(now_viewport.start_ms),
              static_cast<long long>(now_viewport.end_ms),
              static_cast<long long>(center_ms),
              static_cast<long long>(wall_now));
  if (std::llabs(center_ms - wall_now) > 5000) {
    std::printf("test_timeline: timeline now did not locate current time\n");
    return 1;
  }

  // Interval selection must associate with real activity data.
  desktop.exec_command("timeline select " + first_id);
  desktop.pump_until_close(50);
  const auto& selected = desktop.app_runs().front();
  if (selected.activity_id != first_id || selected.pid <= 0 ||
      selected.window_id == 0) {
    std::printf("test_timeline: interval selection lost activity data\n");
    return 1;
  }

  session.stop();
  std::printf("timeline_test OK\n");
  return 0;
}
