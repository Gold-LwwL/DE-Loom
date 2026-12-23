#include "loom/desktop/desktop.h"
#include "loom/desktop/session_runtime.h"
#include "loom/integration/application_registry.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <cassert>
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

void send_key(Display* dpy, Window window, KeySym keysym,
              unsigned int state = 0) {
  XKeyEvent event{};
  event.type = KeyPress;
  event.display = dpy;
  event.window = window;
  event.root = DefaultRootWindow(dpy);
  event.subwindow = None;
  event.time = CurrentTime;
  event.x = 1;
  event.y = 1;
  event.x_root = 1;
  event.y_root = 1;
  event.same_screen = True;
  event.keycode = XKeysymToKeycode(dpy, keysym);
  event.state = state;
  XSendEvent(dpy, window, True, KeyPressMask,
             reinterpret_cast<XEvent*>(&event));
  XFlush(dpy);
}

void send_text(Display* dpy, Window window, const std::string& text) {
  for (char character : text) {
    KeySym keysym = XK_VoidSymbol;
    unsigned int state = 0;
    if (character >= 'a' && character <= 'z') {
      keysym = static_cast<KeySym>(XK_a + (character - 'a'));
    } else if (character >= 'A' && character <= 'Z') {
      keysym = static_cast<KeySym>(XK_A + (character - 'A'));
      state = ShiftMask;
    } else if (character >= '0' && character <= '9') {
      keysym = static_cast<KeySym>(XK_0 + (character - '0'));
    } else if (character == ' ') {
      keysym = XK_space;
    } else if (character == '-') {
      keysym = XK_minus;
    } else if (character == '_') {
      keysym = XK_minus;
      state = ShiftMask;
    } else if (character == '/') {
      keysym = XK_slash;
    } else if (character == '.') {
      keysym = XK_period;
    } else if (character == ':') {
      keysym = XK_semicolon;
      state = ShiftMask;
    }
    if (keysym != XK_VoidSymbol) {
      send_key(dpy, window, keysym, state);
    }
  }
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
    desktop.exec_command("scan /tmp/loom-desktop-e2e");

    Display* dpy = desktop.display_conn()->display();
    const Window main_window = desktop.main_window_id();
    // Use public API to enter command mode and execute commands.
    // This still exercises the full Brain->Task->Scheduler->Worker chain.
    desktop.enter_command_mode();
    desktop.exec_command("request open task t1");
    desktop.pump_until_close(50);
    std::vector<loom::task::Task> tasks = session.tasks()->load_all();
    if (tasks.empty()) {
      std::printf("test_desktop_e2e: request did not create a task\n");
      return 1;
    }
    const std::string task_id = tasks.front().task_id;
    assert(tasks.front().execution == "object_lookup");
    desktop.enter_command_mode();
    desktop.exec_command("approve " + task_id);
    desktop.pump_until_close(50);
    desktop.enter_command_mode();
    desktop.exec_command("run");
    desktop.pump_until_close(50);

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
    loom::task::Task completed;
    assert(session.tasks()->load_task(task_id, completed));
    assert(completed.result.find("task_id=") != std::string::npos ||
           completed.result.find("object_id=") != std::string::npos);
    assert(!desktop.history_for("task", task_id).empty());

    // P0-2/P0-3 E2E: Brain classifies the request, Scheduler dispatches to
    // ApplicationWorker, ApplicationRegistry starts the X11 adapter and the
    // desktop embeds the real xterm window.
    desktop.enter_command_mode();
    desktop.exec_command("request 打开一个终端应用");
    desktop.pump_until_close(50);
    std::vector<loom::task::Task> app_tasks = session.tasks()->load_all();
    std::string app_task_id;
    for (const auto& task : app_tasks) {
      if (task.execution == "application_action") {
        app_task_id = task.task_id;
        break;
      }
    }
    if (app_task_id.empty()) {
      std::printf("test_desktop_e2e: application task not classified\n");
      return 1;
    }
    desktop.enter_command_mode();
    desktop.exec_command("approve " + app_task_id);
    desktop.pump_until_close(50);
    desktop.enter_command_mode();
    desktop.exec_command("run");
    const auto app_deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(10);
    while (!task_completed(session.tasks(), app_task_id) &&
           std::chrono::steady_clock::now() < app_deadline) {
      desktop.pump_until_close(200);
    }
    if (!task_completed(session.tasks(), app_task_id) ||
        desktop.app_runs().empty()) {
      loom::task::Task failed;
      session.tasks()->load_task(app_task_id, failed);
      std::printf("e2e: app task state=%s result=%s\n",
                  loom::task::to_string(failed.state), failed.result.c_str());
      std::printf("test_desktop_e2e: application task did not complete\n");
      return 1;
    }
    loom::task::Task app_completed;
    assert(session.tasks()->load_task(app_task_id, app_completed));
    assert(app_completed.result.find("application action completed") !=
           std::string::npos);
    assert(!desktop.embedded_targets().empty());
    assert(!desktop.history_for("task", app_task_id).empty());
    desktop.exec_command("app close");
    desktop.pump_until_close(200);
    loom::integration::ApplicationRecord closed_record;
    assert(desktop.application_registry() != nullptr);
    assert(desktop.application_registry()->get("xterm", closed_record));
    assert(closed_record.state ==
           loom::integration::ApplicationState::Stopped);

    const char* hold_ms = std::getenv("LOOM_E2E_HOLD_MS");
    if (hold_ms != nullptr && hold_ms[0] != '\0') {
      desktop.pump_until_close(std::atoi(hold_ms));
    }
  }

  session.stop();
  std::printf("desktop_e2e_test OK\n");
  return 0;
}
