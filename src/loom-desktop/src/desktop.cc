#include "loom/desktop/desktop.h"

#include "loom/x11/display.h"
#include "loom/x11/embedding.h"
#include "loom/x11/window.h"

#include "loom/graphics/monitors.h"

#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <atomic>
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

// Monitor scan period (seconds).
constexpr int kMonitorScanIntervalSeconds = 3;

// Renders one frame when the event loop is idle, so background monitor work
// never blocks UI painting.
void render_if_idle(graphics::Renderer& renderer, int timeout_ms) {
  if (!renderer.render_frame()) {
    return;
  }
}

}  // namespace

LoomDesktop::LoomDesktop(const DesktopConfig& config, Logging* logger)
    : display_(), title_(config.display_name.empty() ? "loom" : config.display_name),
      logger_(logger) {
  logger_ = logger;
}

LoomDesktop::~LoomDesktop() {
  monitor_running_ = false;
  if (monitor_thread_.joinable()) {
    monitor_thread_.join();
  }
}

void LoomDesktop::create_layout() {
  Display* dpy = display_.display();
  int screen = display_.screen();

  // Unified desktop main window (single unified desktop per docs/04).
  // Full-screen on the primary display (one-primary-multiple-slave model):
  // size it to the primary monitor's real geometry so the desktop fills the
  // primary screen, and size the layout engine to match so the region rects
  // cover the full window (docs/04).
  graphics::Monitors monitors(display_);
  const graphics::Monitors::ScanResult scan = monitors.scan();
  graphics::MonitorInfo primary;
  for (const auto& out : scan.outputs) {
    if (out.primary) {
      primary = out;
      break;
    }
  }
  int screen_w = primary.w;
  int screen_h = primary.h;
  if (screen_w < 100 || screen_h < 100) {
    // No sane primary detected: fall back to a default full-screen size.
    screen_w = 1920;
    screen_h = 1080;
  }

  // Unified desktop main window (single unified desktop per docs/04). Owned
  // for the whole desktop lifetime so it is never destroyed mid-desktop.
  main_window_ = std::make_unique<loom::x11::BasicWindow>(display_, screen_w,
                                                          screen_h, title_);
  main_window_id_ = main_window_->window_id();

  // P2 layout engine: structural layout computed from window size.
  layout_engine_ = graphics::LayoutEngine::default_profile();
  layout_engine_.resize(screen_w, screen_h);

  for (int i = 0; i < 5; ++i) {
    const graphics::RegionRect rect = layout_engine_.rects()[i];
    if (!rect.visible) {
      continue;
    }
    LayoutContainer container;
    container.name = kLayoutNames[i];
    XSetWindowAttributes attrs = {};
    attrs.event_mask = ExposureMask;
    container.window = XCreateWindow(
        dpy, main_window_id_, rect.x, rect.y, rect.w, rect.h, 0,
        CopyFromParent, InputOutput, CopyFromParent, CWEventMask, &attrs);
    if (container.window == None) {
      std::fprintf(stderr, "loom-desktop: container %s create failed\n",
                    kLayoutNames[i]);
      continue;
    }
    // Map the region container so its content is visible and capturable.
    XMapWindow(dpy, container.window);
    layout_[i] = container;
    if (logger_) {
      char line[160];
      std::snprintf(line, sizeof(line), "container created: %s %dx%d+%d+%d",
                    kLayoutNames[i], rect.w, rect.h, rect.x, rect.y);
      logger_->info(line);
    }
  }

  if (logger_) {
    char line[160];
    std::snprintf(line, sizeof(line),
                  "loom desktop main window %dx%d + layout containers created",
                  screen_w, screen_h);
    logger_->info(line);
  }
}

// Indices of the central container among the five layout slots.
constexpr int kCentralIndex = 2;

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
  bool ok = reparent.attach(layout_[kCentralIndex].window, target);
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

void LoomDesktop::init_graphics() {
  // Display role (master/slave display model, docs/04).
  const char* role_env = std::getenv("LOOM_ROLE");
  if (role_env != nullptr && role_env[0] != '\0') {
    if (role_env[0] == 'm' || role_env[0] == 'M') {
      roles_.set_role(graphics::DisplayRole::Master);
    } else {
      roles_.set_role(graphics::DisplayRole::Slave);
    }
    if (logger_) {
      logger_->info(std::string("display role set to ") +
                    (roles_.is_master() ? "master" : "slave"));
    }
  }

  // Bind the renderer to layout engine and region windows.
  std::vector<graphics::RegionWindow> regions;
  for (int i = 0; i < 5; ++i) {
    graphics::RegionWindow region;
    region.name = kLayoutNames[i];
    region.window = layout_[i].window;
    regions.push_back(region);
  }
  renderer_.init(display_, &layout_engine_, &frame_stats_, regions);
  monitors_.init(display_);

  // Initial monitor scan + background scan thread (non-blocking).
  graphics::Monitors::ScanResult scan_result = monitors_.scan();
  if (logger_) {
    for (const auto& info : scan_result.outputs) {
      char line[128];
      std::snprintf(line, sizeof(line), "display output: %s %dx%d+%d+%d hz=%d primary=%d",
                    info.name.c_str(), info.w, info.h, info.x, info.y,
                    info.refresh_hz, info.primary ? 1 : 0);
      logger_->info(line);
    }
  }
  monitor_running_ = true;
  monitor_thread_ = std::thread([this]() {
    while (monitor_running_) {
      graphics::Monitors::ScanResult result = monitors_.scan();
      for (const auto& name : result.added) {
        if (logger_) {
          logger_->warn("display output added: " + name);
        }
      }
      for (const auto& name : result.removed) {
        if (logger_) {
          logger_->warn("display output removed: " + name);
        }
      }
      std::this_thread::sleep_for(std::chrono::seconds(kMonitorScanIntervalSeconds));
    }
  });

  if (logger_) {
    char line[160];
    std::snprintf(line, sizeof(line),
                  "graphics ready: font/renderer/monitor-role loaded, regions=%zu",
                  regions.size());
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
      // Idle: paint one frame (background rendering does not block events).
      if (logger_ && frame_stats_.frames() > 0) {
        std::printf("[loom] frame render:\n%s", frame_stats_.summary().c_str());
      }
      render_if_idle(renderer_, timeout_ms);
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
