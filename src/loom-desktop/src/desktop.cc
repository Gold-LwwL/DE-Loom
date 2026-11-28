#include "loom/desktop/desktop.h"

#include "loom/x11/display.h"
#include "loom/x11/embedding.h"
#include "loom/x11/window.h"

#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include <sys/types.h>
#include <unistd.h>

namespace loom::desktop {

namespace {

constexpr const char* kLayoutNames[5] = {"header", "navigation", "central",
                                          "context", "timeline"};

// Layout geometry relative to the main window (P1 structural layout; P2
// implements layout algorithms).
constexpr const int kHeaderY = 0;
constexpr const int kHeaderH = 30;
constexpr const int kNavH = 100;
constexpr const int kCentralTop = 30;
constexpr const int kCentralH = 400;
constexpr const int kContextY = 430;
constexpr const int kContextH = 100;
constexpr const int kTimelineY = 530;
constexpr const int kTimelineH = 200;

}  // namespace

LoomDesktop::LoomDesktop(const DesktopConfig& config, Logging* logger)
    : display_(), title_(config.display_name.empty() ? "loom" : config.display_name),
      logger_(logger) {
  logger_ = logger;
}

LoomDesktop::~LoomDesktop() = default;

void LoomDesktop::create_layout() {
  Display* dpy = display_.display();
  int screen = display_.screen();

  // Unified desktop main window (single unified desktop per docs/04). Owned
  // for the whole desktop lifetime so it is never destroyed mid-desktop.
  main_window_ = std::make_unique<loom::x11::BasicWindow>(display_, 800, 600, title_);
  main_window_id_ = main_window_->window_id();
  layout_[2].window = main_window_id_;
  layout_[2].name = "central";

  // Basic structural containers with relative geometry to the main window.
  create_container(layout_[0]);  // header
  create_container(layout_[1]);  // navigation
  create_container(layout_[2]);  // central viewport/host
  create_container(layout_[3]);  // context/inspector
  create_container(layout_[4]);  // timeline

  if (logger_) {
    logger_->info("loom desktop main window + layout containers created");
  }
}

void LoomDesktop::create_container(LayoutContainer& target) {
  Display* dpy = display_.display();
  int screen = display_.screen();
  Window main = main_window_id_;

  int x = 0, y = 0, w = 0, h = 0;
  if (target.name == "header")      { x = 0;     y = 0;     w = 120; h = 30; }
  else if (target.name == "navigation") { x = 0;     y = 30;   w = 160; h = 100; }
  else if (target.name == "central")     { x = 160;  y = 30;   w = 560; h = 400; }
  else if (target.name == "context")    { x = 720;  y = 30;   w = 280; h = 100; }
  else                                { x = 160;  y = 430;  w = 640; h = 200; }  // timeline

  XSetWindowAttributes attrs = {};
  attrs.background_pixel = BlackPixel(dpy, screen);
  attrs.event_mask = SubstructureNotifyMask | ExposureMask;
  attrs.override_redirect = False;

  target.window = XCreateWindow(dpy, main, x, y, w, h, 0, CopyFromParent,
                                InputOutput, CopyFromParent,
                                CWEventMask | CWBackPixel | CWOverrideRedirect, &attrs);
  target.visible = true;
  if (logger_) {
    char line[160];
    std::snprintf(line, sizeof(line), "container created: %s %dx%d+%d+%d",
                  target.name.c_str(), w, h, x, y);
    logger_->info(line);
  }
}

void LoomDesktop::embed_xterm(bool force) {
  if (!force) {
    return;
  }
  Display* dpy = display_.display();

  pid_t pid = fork();
  if (pid == 0) {
    execlp("xterm", "xterm", nullptr);
    _exit(127);
  }
  if (logger_) {
    logger_->info("embedded application xterm launched (pid=" +
                  std::to_string(pid) + ")");
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(2000));

  // Discover the top-level client window.
  loom::x11::WindowDiscoverer discoverer(display_);
  auto after = discoverer.discover();
  Window target = None;
  for (const auto& info : after) {
    if (info.is_viewable &&
        (info.name.find("xterm") != std::string::npos ||
         info.wm_class.find("xterm") != std::string::npos) &&
        target == None) {
      target = info.window;
    }
  }
  if (target == None) {
    if (logger_) {
      logger_->warn("xterm window not found after launch");
    }
    return;
  }

  loom::x11::ReparentEngine reparent(display_);
  bool ok = reparent.attach(layout_[2].window, target);
  if (!ok) {
    if (logger_) {
      logger_->warn("reparent xterm into central container failed");
    }
    return;
  }

  // Ensure input focus is on the embedded client.
  XSetInputFocus(dpy, target, RevertToParent, CurrentTime);
  XSync(dpy, False);

  policy_.register_started("xterm", pid);
  if (logger_) {
    char line[160];
    std::snprintf(line, sizeof(line),
                  "xterm embedded under central container (id=0x%lx)",
                  static_cast<unsigned long>(target));
    logger_->info(line);
  }
}

bool LoomDesktop::pump_until_close(int timeout_ms) {
  Display* dpy = display_.display();
  Atom delete_atom = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
  const auto begin = std::chrono::steady_clock::now();
  while (true) {
    if (timeout_ms > 0) {
      const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - begin);
      if (elapsed.count() >= timeout_ms) {
        return true;  // clean close by deadline
      }
    }
    XEvent event;
    XSync(dpy, False);
    if (XPending(dpy) == 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      continue;
    }
    // XNextEvent returns nonzero when an X protocol error was queued; this does
    // not mean the window is gone, so log and keep pumping. Close is decided
    // by DestroyNotify / WM_DELETE_WINDOW / deadline only.
    if (XNextEvent(dpy, &event) != 0) {
      if (logger_) {
        logger_->warn("XNextEvent reported an X protocol error; continuing");
      }
      continue;
    }
    if (event.type == DestroyNotify) {
      return false;
    }
    if (event.type == ClientMessage &&
        event.xclient.type == delete_atom) {
      return false;
    }
  }
}

void LoomDesktop::pump_forever() {
  while (true) {
    Display* dpy = display_.display();
    XSync(dpy, False);
    while (XPending(dpy) > 0) {
      XEvent event;
      XNextEvent(dpy, &event);
      (void)event;
    }
    std::this_thread::yield();
  }
}

}  // namespace loom::desktop
