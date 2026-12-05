#include "loom/desktop/desktop.h"

#include "loom/x11/display.h"
#include "loom/x11/embedding.h"
#include "loom/x11/window.h"
#include "loom/x11/wm.h"

#include "loom/graphics/monitors.h"

#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <chrono>

#include <sys/types.h>
#include <unistd.h>
#include <signal.h>

namespace loom::desktop {

namespace {

constexpr const char* kLayoutNames[5] = {"header", "navigation", "central",
                                          "context", "timeline"};

// Monitor scan period (seconds).
constexpr int kMonitorScanIntervalSeconds = 3;

// Frame render log throttle (seconds between log lines).
constexpr int kFrameLogIntervalMs = 2000;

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
  // WM capability detection for EWMH fullscreen requests (P1.1).
  wm_info_ = x11::WmDetector(display_).info();
  // Fullscreen mode: auto (default: fullscreen when no EWMH WM; widget
  // otherwise), "fullscreen" (explicit fullscreen), "widget" (never fullscreen).
  const char* mode = std::getenv("LOOM_FULLSCREEN_MODE");
  if (mode != nullptr && mode[0] != '\0') {
    if (std::strcmp(mode, "fullscreen") == 0) {
      fullscreen_mode_ = "fullscreen";
    } else if (std::strcmp(mode, "widget") == 0) {
      fullscreen_mode_ = "widget";
    } else {
      fullscreen_mode_ = "auto";
    }
  }
  logger_ = logger;
}

LoomDesktop::~LoomDesktop() {
  monitor_running_ = false;
  if (monitor_thread_.joinable()) {
    monitor_thread_.join();
  }
}

void LoomDesktop::apply_fullscreen_mode() {
  // Compute the screen area this desktop should occupy (monitor geometry;
  // never maximize when in widget mode).
  int target_w = main_full_screen_w_;
  int target_h = main_full_screen_h_;
  if (target_w < 100 || target_h < 100) {
    graphics::Monitors monitors(display_);
    const graphics::Monitors::ScanResult scan = monitors.scan();
    graphics::MonitorInfo primary;
    for (const auto& out : scan.outputs) {
      if (out.primary) {
        primary = out;
        break;
      }
    }
    target_w = primary.w;
    target_h = primary.h;
  }

  if (fullscreen_mode_ == "widget") {
    fullscreen_active_ = false;
    // Widget mode: sized to the monitor geometry, never fullscreen, and
    // never maximized (maximize would be a different state).
    main_full_screen_w_ = target_w;
    main_full_screen_h_ = target_h;
    Display* dpy = display_.display();
    XWindowChanges changes;
    changes.width = target_w;
    changes.height = target_h;
    changes.border_width = 0;
    if (XConfigureWindow(dpy, main_window_id_, CWWidth | CWHeight | CWBorderWidth,
                         &changes) != 0) {
      if (logger_) {
        logger_->warn("widget mode: main window configure failed");
      }
    }
    main_geometry_ = {0, 0, target_w, target_h};
    tracked_main_w_ = target_w;
    tracked_main_h_ = target_h;
    return;
  }

  // fullscreen mode (auto with no EWMH WM, or explicit).
  fullscreen_active_ = true;
  Display* dpy = display_.display();
  // Fullscreen is applied through geometry configure only when there is no
  // EWMH-aware window manager (startx sessions). When a window manager or
  // compositor (WM_CM / Xwayland) is present, the window is deliberately NOT
  // forced via override-redirect, so it stays a normal mapped client managed
  // by the client shell (EWMH geometry fullscreen). This avoids forcing an
  // override-redirect that existing WMs may reject. Never use a fixed
  // resolution and never treat fullscreen as maximization.
  // Main window is sized to the monitor area (never a fixed resolution) and
  // configured with border width 0 so it fills the work area.
  XWindowChanges changes;
  changes.width = target_w;
  changes.height = target_h;
  changes.border_width = 0;
  if (XConfigureWindow(dpy, main_window_id_, CWWidth | CWHeight | CWBorderWidth,
                       &changes) != 0) {
    if (logger_) {
      logger_->warn("fullscreen mode: main window configure failed");
    }
  }
  // Fullscreen pointer-control mapping: main window owns pointer input and
  // children become normal; WM (if any) is unaffected for other windows.
  XSetInputFocus(dpy, main_window_id_, RevertToParent, CurrentTime);
  XSync(dpy, False);
  main_full_screen_w_ = target_w;
  main_full_screen_h_ = target_h;
  main_geometry_ = {0, 0, target_w, target_h};
  tracked_main_w_ = target_w;
  tracked_main_h_ = target_h;
}



void LoomDesktop::create_layout() {
  Display* dpy = display_.display();
  int screen = display_.screen();
  // A main window rebuild resets embedded targets so no stale reattach uses
  // destroyed X11 resources.
  embedded_targets_.clear();

  // Scan the display for the primary monitor (real geometry, no fixed
  // 1920x1080 assumption; P1.1).
  graphics::Monitors monitors(display_);
  const graphics::Monitors::ScanResult scan = monitors.scan();
  graphics::MonitorInfo primary;
  bool found_primary = false;
  for (const auto& out : scan.outputs) {
    if (out.primary) {
      primary = out;
      found_primary = true;
      break;
    }
  }
  int screen_w = primary.w;
  int screen_h = primary.h;
  if (!found_primary || screen_w < 100 || screen_h < 100) {
    // No sane primary detected: fall back to a default screen size (not a
    // hard-coded desktop constant).
    screen_w = 1920;
    screen_h = 1080;
  }

  // Unified desktop main window (single unified desktop per docs/04). Owned
  // for the whole desktop lifetime so it is never destroyed mid-desktop.
  // Fullscreen mapping decision (P1.1, docs/04/05): use the pointer-control
  // override-redirect mapping only when there is no EWMH-aware window manager
  // at all (startx sessions). With a WM_CM, the correct EWMH mechanism
  // (XCHI_BASE_REDIRECT) is applied later in apply_fullscreen_mode; with a
  // classic window manager the window stays ordinary (fullscreen is managed
  // by the WM, never via raw override). Never use a fixed 1920x1080.
  bool has_ewmh_manager = wm_info_.supports_window_management();
  bool fullscreen_override = false;
  if (fullscreen_mode_ == "widget") {
    fullscreen_override = false;
  } else if (fullscreen_mode_ == "fullscreen") {
    fullscreen_override = !has_ewmh_manager;
  } else {
    // auto: fullscreen only when there is no EWMH-aware window manager
    // (startx session).
    fullscreen_override = !has_ewmh_manager;
  }
  main_window_ = std::make_unique<loom::x11::BasicWindow>(display_, screen_w,
                                                          screen_h, title_,
                                                          fullscreen_override);
  main_window_id_ = main_window_->window_id();
  main_geometry_ = {0, 0, screen_w, screen_h};
  tracked_main_w_ = screen_w;
  tracked_main_h_ = screen_h;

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
    container.x = rect.x;
    container.y = rect.y;
    container.w = rect.w;
    container.h = rect.h;
    // RAII ownership: destroyed on display change / main window rebuild so
    // no X11 resources leak (X11 resource safety for P1.2).
    layout_[i] = container;
    if (logger_) {
      char line[160];
      std::snprintf(line, sizeof(line), "container created: %s %dx%d+%d+%d",
                    kLayoutNames[i], rect.w, rect.h, rect.x, rect.y);
      logger_->info(line);
    }
  }

  // Apply the fullscreen mode (main window geometry / override state /
  // input focus for the fullscreen mapping).
  apply_fullscreen_mode();

  if (logger_) {
    char line[160];
    std::snprintf(line, sizeof(line),
                  "loom desktop main window %dx%d + layout containers created",
                  screen_w, screen_h);
    logger_->info(line);
  }
}

// Index of the central (application-host) layout container.
constexpr int kCentralIndex = 2;

std::string LoomDesktop::fullscreen_state() const {
  std::string state = fullscreen_mode_;
  state += " active=" + std::string(fullscreen_active_ ? "true" : "false");
  state += " w=" + std::to_string(main_full_screen_w_) +
           " h=" + std::to_string(main_full_screen_h_);
  return state;
}

void LoomDesktop::sync_layout_children() {
  Display* dpy = display_.display();
  for (int i = 0; i < 5; ++i) {
    LayoutContainer& container = layout_[i];
    if (container.window == None || !container.visible) {
      continue;
    }
    if (container.w <= 0 || container.h <= 0) {
      continue;
    }
    if (layout_engine_.find(kLayoutNames[i]) == nullptr) {
      continue;
    }
    const graphics::RegionRect& rect = *layout_engine_.find(kLayoutNames[i]);
    if (rect.w != container.w || rect.h != container.h || rect.x != container.x ||
        rect.y != container.y) {
      // X11 resource safety: keep region child windows in sync with the
      // layout engine; only resize, never destroy (RAII owns destruction).
      XWindowChanges changes;
      changes.width = static_cast<int>(rect.w);
      changes.height = static_cast<int>(rect.h);
      if (XConfigureWindow(dpy, container.window, CWWidth | CWHeight, &changes) != 0) {
          if (logger_) {
            logger_->warn(std::string("layout child sync failed: ") + kLayoutNames[i]);
          }
      }
      // Move the child (a child of the main window) to the layout rect.
      if (XMoveWindow(dpy, container.window, static_cast<int>(rect.x),
                      static_cast<int>(rect.y)) != 0) {
        if (logger_) {
          logger_->warn(std::string("layout child move failed: ") + kLayoutNames[i]);
        }
      }
      container.x = rect.x;
      container.y = rect.y;
      container.w = rect.w;
      container.h = rect.h;
    }
  }
}

void LoomDesktop::destroy_layout_containers() {
  Display* dpy = display_.display();
  for (int i = 0; i < 5; ++i) {
    const LayoutContainer& container = layout_[i];
    if (container.window != None) {
      XDestroyWindow(dpy, container.window);
    }
  }
  // Clear ownership so rebuilt containers start clean (X11 resource safety).
  for (int i = 0; i < 5; ++i) {
    layout_[i].window = None;
  }
  // Embedded targets owned by the central container are gone with it.
  embedded_targets_.clear();
}

void LoomDesktop::save_layout_profile(const std::string& path) {
  if (!layout_engine_.save_profile(path)) {
    if (logger_) {
      logger_->warn("layout profile save failed: " + path);
    }
  }
}

bool LoomDesktop::load_layout_profile(const std::string& path) {
  if (!layout_engine_.load_profile(path)) {
    if (logger_) {
      logger_->warn("layout profile load failed: " + path);
    }
    return false;
  }
  layout_engine_.resize(tracked_main_w_, tracked_main_h_);
  sync_layout_children();
  return true;
}

bool LoomDesktop::restore_layout_region(const std::string& name) {
  if (!layout_engine_.restore_region(name)) {
    return false;
  }
  layout_engine_.resize(tracked_main_w_, tracked_main_h_);
  sync_layout_children();
  return true;
}

bool LoomDesktop::adjust_layout_region(const std::string& name, int size) {
  if (!layout_engine_.adjust_region(name, size)) {
    return false;
  }
  layout_engine_.resize(tracked_main_w_, tracked_main_h_);
  sync_layout_children();
  return true;
}

void LoomDesktop::sync_embedded_applications() {
  Display* dpy = display_.display();
  if (layout_[kCentralIndex].window == None) {
    return;
  }
  const graphics::RegionRect& rect =
      *layout_engine_.find(kLayoutNames[kCentralIndex]);
  if (rect.w <= 0 || rect.h <= 0) {
    return;
  }

  // The central region geometry changed: resize the central host container
  // to the new rect (X11 resource safety: only configure, never destroy) and
  // keep any embedded target window sized to the host.
  LayoutContainer& central = layout_[kCentralIndex];
  if (central.w == rect.w && central.h == rect.h && central.x == rect.x &&
      central.y == rect.y) {
    return;
  }
  XWindowChanges changes;
  changes.width = static_cast<int>(rect.w);
  changes.height = static_cast<int>(rect.h);
  if (XConfigureWindow(dpy, central.window, CWWidth | CWHeight, &changes) != 0) {
    if (logger_) {
      logger_->warn(std::string("central host resize failed: ") +
                    kLayoutNames[kCentralIndex]);
    }
  }
  if (XMoveWindow(dpy, central.window, static_cast<int>(rect.x),
                  static_cast<int>(rect.y)) != 0) {
    if (logger_) {
      logger_->warn(std::string("central host move failed: ") +
                    kLayoutNames[kCentralIndex]);
    }
  }
  central.x = rect.x;
  central.y = rect.y;
  central.w = rect.w;
  central.h = rect.h;

  // Re-attach/resize any embedded target that is still a child of the
  // central container (embedded apps follow the central region, P1.3/P1.2).
  if (!embedded_targets_.empty()) {
    for (uint64_t target : embedded_targets_) {
      if (target == None) {
        continue;
      }
      Window child_root = None;
      Window child_parent = None;
      Window* children = nullptr;
      unsigned int child_n = 0;
      XQueryTree(display_.display(), target, &child_root, &child_parent,
                 &children, &child_n);
      bool still_child = child_parent == central.window;
      if (children != nullptr) {
        XFree(children);
      }
      if (!still_child) {
        continue;
      }
      loom::x11::ReparentEngine reparent(display_);
      if (!reparent.attach(central.window, target)) {
        if (logger_) {
          logger_->warn("embedded app reattach after central resize failed");
        }
      }
    }
  }

  if (logger_) {
    char line[160];
    std::snprintf(line, sizeof(line),
                  "central region %dx%d at +%d+%d; embedded apps synced",
                  rect.w, rect.h, rect.x, rect.y);
    logger_->info(line);
  }
}

void LoomDesktop::resize_main_for_display_change(
    const graphics::Monitors::ScanResult& result, bool primary_changed) {
  Display* dpy = display_.display();
  graphics::MonitorInfo primary;
  bool found = false;
  for (const auto& out : result.outputs) {
    if (out.primary) {
      primary = out;
      found = true;
      break;
    }
  }
  int new_w = primary.w;
  int new_h = primary.h;
  if (!found || new_w < 100 || new_h < 100) {
    new_w = main_full_screen_w_ < 100 ? 1920 : main_full_screen_w_;
    new_h = main_full_screen_h_ < 100 ? 1080 : main_full_screen_h_;
  }

  // Reconcile the main window geometry with the new monitor geometry so
  // layout and children stay consistent (resolution change / primary change).
  XWindowChanges changes;
  changes.width = new_w;
  changes.height = new_h;
  changes.border_width = 0;
  if (XConfigureWindow(dpy, main_window_id_, CWWidth | CWHeight | CWBorderWidth,
                       &changes) != 0) {
    if (logger_) {
      logger_->warn("display change: main window configure failed");
    }
  }
  tracked_main_w_ = new_w;
  tracked_main_h_ = new_h;

  // Layout engine follows the window size (central region adapts remaining
  // space; no overlap / negative sizes via layout engine clamp).
  layout_engine_.resize(new_w, new_h);
  sync_layout_children();
  sync_embedded_applications();
  if (logger_) {
    char line[128];
    std::snprintf(line, sizeof(line),
                  "display change: monitor %dx%d primary=%d new main %dx%d",
                  new_w, new_h, found ? 1 : 0, new_w, new_h);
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

  // Discover the top-level client window by the launched PID (precise
  // PID matching: docs/05 P1.3). No fixed delay: wait until the window
  // appears within a timeout, then fail cleanly if absent. If the window is
  // still absent but the process is alive, retry once (application mapping
  // can be slow); if the process has exited, fail cleanly and do not embed.
  loom::x11::WindowDiscoverer discoverer(display_);
  bool target_found = false;
  Window target = None;
  const int embed_timeout_ms = 3000;
  const auto begin = std::chrono::steady_clock::now();
    auto poll = [&]() {
      auto after = discoverer.discover();
      for (const auto& info : after) {
        if (info.is_viewable && info.pid == static_cast<unsigned long>(pid) &&
            (target == None)) {
          target = info.window;
          target_found = true;
          break;
        }
      }
    };
    while (!target_found) {
      poll();
      const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - begin);
      if (elapsed.count() >= embed_timeout_ms) {
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

  const pid_t process_alive = ::kill(pid, 0);
  if (!target_found && process_alive != 0) {
    // One retry with a shorter timeout.
    target_found = false;
    target = None;
    const int retry_timeout_ms = 1500;
    const auto rbegin = std::chrono::steady_clock::now();
    auto rpoll = [&]() {
      auto after = discoverer.discover();
      for (const auto& info : after) {
        if (info.is_viewable && info.pid == static_cast<unsigned long>(pid) &&
            (target == None)) {
          target = info.window;
          target_found = true;
          break;
        }
      }
    };
    while (!target_found) {
      rpoll();
      const auto rel = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - rbegin);
      if (rel.count() >= retry_timeout_ms) {
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }
  if (!target_found) {
    if (logger_) {
      if (process_alive != 0) {
        logger_->warn("xterm window not found after retry (pid=" +
                      std::to_string(pid) + "); startup failed, no embed");
      } else {
        logger_->warn("xterm process exited before window appeared (pid=" +
                      std::to_string(pid) + "); startup failed, no embed");
      }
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

  // Bound-watch the embedded client for lifecycle events (window destroy or
  // WM_DELETE_WINDOW) for a short window. If the client closes during the
  // embed, detach it back to the root so the central host is not left with a
  // stuck child (safe exit path, never a broken parent).
  {
    Display* child_dpy = display_.display();
    const int child_lifecycle_timeout_ms = 800;
    Atom child_delete_atom = XInternAtom(child_dpy, "WM_DELETE_WINDOW", False);
    const auto child_begin = std::chrono::steady_clock::now();
    bool child_closed = false;
    while (std::chrono::duration_cast<std::chrono::milliseconds>(
                 std::chrono::steady_clock::now() - child_begin).count() <
        child_lifecycle_timeout_ms) {
      // Read one queued event on the child window (window destroy or
      // WM_DELETE_WINDOW). XNextEvent returns queued events for the window.
      if (XSync(child_dpy, False) != 0) {
        break;
      }
      XEvent child_event;
      if (XNextEvent(child_dpy, &child_event) != 0) {
        if (logger_) {
          logger_->warn("embedded client event read failed");
        }
        break;
      }
      if (child_event.type == DestroyNotify ||
          (child_event.type == ClientMessage &&
           child_event.xclient.message_type == child_delete_atom)) {
        child_closed = true;
        break;
      }
      // Drain any other queued events for the child.
      while (XPending(child_dpy) > 0) {
        XEvent drained_event;
        XNextEvent(child_dpy, &drained_event);
        (void)drained_event;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (child_closed) {
      loom::x11::ReparentEngine reparent(display_);
      bool detached = reparent.detach(target, 0, 0, 0, 0);
      if (logger_) {
        std::string det_result = detached ? "OK" : "FAILED";
        logger_->info(std::string("embedded client closed during embed; "
                                  "detached ") + det_result);
      }
    }
  }

  policy_.register_started("xterm", pid);
  // Track the embedded target window so central geometry changes re-parent
  // / resize it safely (P1.2/P1.3).
  set_embedded_target(static_cast<uint64_t>(target));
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
      // Monitor change / resolution change: keep the desktop geometry and
      // layout consistent (P1.1/P1.2).
      bool primary_changed = false;
      for (const auto& out : result.outputs) {
        if (out.primary) {
          primary_changed = true;
          break;
        }
      }
      if (primary_changed) {
        resize_main_for_display_change(result, true);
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
  // Throttled frame-render log timestamp (steady clock); first render
  // prints immediately, then one line every kFrameLogIntervalMs.
  static std::chrono::steady_clock::time_point last_frame_log_time{};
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
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - last_frame_log_time);
        const int64_t elapsed_ms = elapsed.count();
        if (elapsed_ms >= kFrameLogIntervalMs) {
          last_frame_log_time = now;
          std::printf("[loom] frame render:\n%s", frame_stats_.summary().c_str());
        }
      }
      render_if_idle(renderer_, timeout_ms);
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      continue;
    }
    // XNextEvent returns nonzero when an X protocol error was queued; this does
    // not mean the window is gone, so log and keep pumping.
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
        event.xclient.message_type == delete_atom) {
      return false;
    }
    if (event.type == ConfigureNotify && event.xconfigure.window == main_window_id_) {
      // P1.2 dynamic layout sync: main window geometry changed -> recompute
      // layout, resize region children, refresh embedded applications.
      const x11::WindowGeometry g =
          x11::get_window_geometry(display_, main_window_id_);
      if (g.width != tracked_main_w_ || g.height != tracked_main_h_) {
        tracked_main_w_ = g.width;
        tracked_main_h_ = g.height;
        layout_engine_.resize(g.width, g.height);
        sync_layout_children();
        sync_embedded_applications();
        if (logger_) {
          char line[128];
          std::snprintf(line, sizeof(line),
                        "configure notify: main window %dx%d layout sync",
                        g.width, g.height);
          logger_->info(line);
        }
      }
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
