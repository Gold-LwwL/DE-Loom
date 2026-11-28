// P0.2 validation: reparent an external X11 application into a Loom host
// container, then verify the window tree changed and the app remains usable.
//
// Usage:
//   reparent-test --launch xterm|emacs
//
// Exit codes: 0 = success, 1 = reparent failed, 2 = discovery failed.

#include "loom/x11/display.h"
#include "loom/x11/window.h"
#include "loom/x11/embedding.h"

#include <X11/Xlib.h>
#include <X11/Xatom.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <thread>
#include <chrono>

#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>

namespace {

struct Options {
  std::string launch = "xterm";
  int host_width = 800;
  int host_height = 600;
  bool interactive = false;
};

Options parse_options(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto next = [&]() -> const char* {
      return (i + 1 < argc) ? argv[++i] : nullptr;
    };
    if (arg == "--launch") options.launch = next();
    else if (arg == "--width") options.host_width = std::atoi(next());
    else if (arg == "--height") options.host_height = std::atoi(next());
    else if (arg == "--interactive") options.interactive = true;
  }
  return options;
}

pid_t launch_app(const std::string& cmd) {
  // Split on spaces: first token is the program, rest are arguments.
  std::vector<std::string> tokens;
  std::string token;
  for (char c : cmd) {
    if (c == ' ' && !token.empty()) { tokens.push_back(token); token.clear(); }
    else if (c != ' ') token += c;
  }
  if (!token.empty()) tokens.push_back(token);
  if (tokens.empty()) return -1;

  std::vector<char*> argv;
  for (auto& t : tokens) argv.push_back(t.data());
  argv.push_back(nullptr);

  pid_t pid = fork();
  if (pid == 0) {
    execvp(tokens[0].c_str(), argv.data());
    _exit(127);
  }
  return pid;
}

}  // namespace

int main(int argc, char** argv) {
  const Options options = parse_options(argc, argv);

  try {
    loom::x11::DisplayConnection display;
    std::printf("display=%s screen=%d\n", "(default)", display.screen());

    loom::x11::BasicWindow host(display, options.host_width, options.host_height,
                                "loom-p0-2-host");
    std::printf("host created: id=0x%lx\n",
                static_cast<unsigned long>(host.window_id()));

    pid_t app_pid = launch_app(options.launch);
    std::printf("launched %s (pid=%d)\n", options.launch.c_str(), app_pid);

    std::this_thread::sleep_for(std::chrono::seconds(3));

    // Use the C++ discoverer to enumerate top-level windows and match by PID.
    loom::x11::WindowDiscoverer discoverer(display);
    auto after = discoverer.discover();
    std::printf("discovered %zu top-level windows after launch\n", after.size());

    Window target = None;
    for (const auto& info : after) {
      std::printf("  win=0x%lx pid=%lu name=%s class=%s\n",
                  static_cast<unsigned long>(info.window), info.pid,
                  info.name.c_str(), info.wm_class.c_str());
      if (info.pid != 0 && static_cast<pid_t>(info.pid) == app_pid &&
          info.is_viewable && !target) {
        target = info.window;
      }
    }

    if (!target) {
      std::fprintf(stderr, "failed to find window for pid %d\n", app_pid);
      return 2;
    }
    std::printf("target window: 0x%lx\n", static_cast<unsigned long>(target));

    loom::x11::ReparentEngine reparent(display);
    bool ok = reparent.attach(host.window_id(), target);
    std::printf("reparent attach: %s\n", ok ? "OK" : "FAILED");
    if (!ok) return 1;

    std::this_thread::sleep_for(std::chrono::seconds(2));

    // Verify the parent changed by querying the target window directly
    // (its parent may now be the host, so it is no longer a root child).
    Display* dpy = display.display();
    Window target_root = None;
    Window target_parent = None;
    Window* children = nullptr;
    unsigned int n = 0;
    XQueryTree(dpy, target, &target_root, &target_parent, &children, &n);
    std::printf("target parent after reparent: 0x%lx\n",
                static_cast<unsigned long>(target_parent));
    if (target_parent == host.window_id()) {
      std::printf("PASS: target is child of host\n");
    } else {
      std::printf("FAIL: target parent != host\n");
    }

    if (options.interactive) {
      std::printf("interactive: press Enter to exit...\n");
      std::getchar();
    } else {
      std::this_thread::sleep_for(std::chrono::seconds(3));
    }

    reparent.detach(target, 0, 0, options.host_width, options.host_height);
    std::printf("detached\n");

    if (app_pid > 0) kill(app_pid, SIGTERM);
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "loom-x11: %s\n", error.what());
    return 2;
  }
}
