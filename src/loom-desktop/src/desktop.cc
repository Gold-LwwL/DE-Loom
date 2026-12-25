#include "loom/desktop/desktop.h"

#include "desktop_timeline_internal.h"

#include "loom/x11/display.h"
#include "loom/x11/embedding.h"
#include "loom/x11/window.h"
#include "loom/x11/wm.h"

#include "loom/graphics/monitors.h"

#include "loom/platform/event_store.h"
#include "loom/platform/question_store.h"

#include "loom/object/object_store.h"
#include "loom/object/scanner.h"
#include "loom/task/task_store.h"
#include "loom/brain/brain.h"
#include "loom/interaction/command_parser.h"
#include "loom/interaction/operation.h"
#include "loom/interaction/shortcuts.h"
#include "loom/manual/manual.h"
#include "loom/schedule/scheduler.h"
#include "loom/schedule/worker.h"
#include "loom/schedule/builtin_workers.h"
#include "loom/integration/application_registry.h"

#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <pango/pangocairo.h>
#include <glib-object.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cctype>
#include <cerrno>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <functional>
#include <string>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <chrono>
#include <vector>
#include <utility>

#include <sys/types.h>
#include <unistd.h>
#include <signal.h>

namespace loom::desktop {

namespace {

int color_role_index(const std::string& role);
bool parse_hex_color(const std::string& text, float out[3]);
std::string trimmed(const std::string& value);
std::string lowered(std::string value);

using timeline_detail::format_clock_ms;
using timeline_detail::format_timeline_day;

std::string payload_field(const std::string& payload,
                          const std::string& key) {
  const std::string needle = key + "=";
  const std::size_t pos = payload.find(needle);
  if (pos == std::string::npos) {
    return std::string();
  }
  const std::size_t begin = pos + needle.size();
  const std::size_t end = payload.find(' ', begin);
  return payload.substr(begin, end == std::string::npos ? std::string::npos
                                                        : end - begin);
}

constexpr const char* kLayoutNames[5] = {"header", "navigation", "central",
                                          "context", "timeline"};

// The layout containers use the unified names above, while the LayoutEngine
// stores its rectangles under structural names (top/left/center/right/bottom).
// Engine lookups must use the structural names; only the model lookup maps.
constexpr const char* kEngineRegionNames[5] = {"top", "left", "center", "right",
                                                "bottom"};

constexpr int kTextBlockPadding = 8;
constexpr int kTextBlockLineGap = 4;

std::vector<std::pair<std::size_t, std::size_t>> paginate_text_lines(
    const std::vector<int>& line_heights, int max_height) {
  std::vector<std::pair<std::size_t, std::size_t>> pages;
  if (line_heights.empty()) {
    pages.emplace_back(0, 0);
    return pages;
  }
  std::size_t start = 0;
  int used = kTextBlockPadding * 2;
  for (std::size_t index = 0; index < line_heights.size(); ++index) {
    const int line_h = line_heights[index];
    const int gap = index + 1 < line_heights.size() ? kTextBlockLineGap : 0;
    if (used + line_h + gap > max_height && index > start) {
      pages.emplace_back(start, index);
      start = index;
      used = kTextBlockPadding * 2;
    }
    used += line_h + gap;
  }
  pages.emplace_back(start, line_heights.size());
  return pages;
}

// Monitor scan period (seconds).
constexpr int kMonitorScanIntervalSeconds = 3;

// Frame render log throttle (seconds between log lines).
constexpr int kFrameLogIntervalMs = 2000;

graphics3d::ObjectSpec make_spatial_node(const std::string& id, int color,
                                         double x, double y, double z,
                                         double sx, double sy, double sz) {
  graphics3d::ObjectSpec spec;
  spec.id = id;
  spec.name = id;
  spec.type = 0;
  spec.position[0] = x;
  spec.position[1] = y;
  spec.position[2] = z;
  spec.scale[0] = sx;
  spec.scale[1] = sy;
  spec.scale[2] = sz;
  spec.color = color;
  spec.visible = true;
  return spec;
}

class ObjectLookupWorker final : public loom::schedule::Worker {
 public:
  ObjectLookupWorker(loom::object::ObjectStore* objects,
                     loom::task::TaskStore* tasks,
                     const loom::task::Task& task)
      : objects_(objects), tasks_(tasks), task_(task) {}

  std::string name() const override { return "object_lookup"; }

  loom::schedule::WorkerResult execute(
      loom::schedule::WorkerContext& context) override {
    if (context.cancelled.load()) {
      return {false, "", "cancelled", false};
    }
    if (context.report_progress) context.report_progress(20);
    if (context.checkpoint) context.checkpoint("resolving task targets");

    std::vector<std::string> targets;
    const std::string prefix = "targets=";
    const std::size_t pos = task_.parameters.find(prefix);
    if (pos != std::string::npos) {
      std::string rest = task_.parameters.substr(pos + prefix.size());
      const std::size_t end = rest.find(';');
      if (end != std::string::npos) rest = rest.substr(0, end);
      std::size_t start = 0;
      while (start <= rest.size()) {
        const std::size_t sep = rest.find(';', start);
        const std::string target =
            rest.substr(start, sep == std::string::npos ? std::string::npos
                                                        : sep - start);
        if (!target.empty()) targets.push_back(target);
        if (sep == std::string::npos) break;
        start = sep + 1;
      }
    }

    if (context.cancelled.load()) {
      return {false, "", "cancelled", false};
    }
    if (context.report_progress) context.report_progress(55);

    for (const std::string& target : targets) {
      if (objects_ != nullptr) {
        const std::vector<std::string> matches = objects_->search(target);
        if (!matches.empty()) {
          loom::object::Object object;
          if (objects_->get(matches.front(), object)) {
            if (context.report_progress) context.report_progress(100);
            return {true, "object_id=" + object.object_id +
                              " path=" + object.path, "", false};
          }
        }
      }
      if (tasks_ != nullptr) {
        loom::task::Task found;
        if (tasks_->load_task(target, found)) {
          if (context.report_progress) context.report_progress(100);
          return {true, "task_id=" + found.task_id + " state=" +
                            loom::task::to_string(found.state), "", false};
        }
      }
    }

    if (context.cancelled.load()) {
      return {false, "", "cancelled", false};
    }
    if (context.report_progress) context.report_progress(100);
    const std::size_t object_count =
        objects_ != nullptr ? objects_->load_all().size() : 0;
    return {true, "no target resolved; objects=" +
                      std::to_string(object_count), "", false};
  }

  bool cancel() override { return true; }

 private:
  loom::object::ObjectStore* objects_ = nullptr;
  loom::task::TaskStore* tasks_ = nullptr;
  loom::task::Task task_;
};

std::map<std::string, std::string> parse_task_parameters(
    const std::string& parameters) {
  std::map<std::string, std::string> result;
  std::size_t start = 0;
  while (start <= parameters.size()) {
    const std::size_t end = parameters.find(';', start);
    const std::string item =
        parameters.substr(start, end == std::string::npos
                                     ? std::string::npos
                                     : end - start);
    const std::size_t equals = item.find('=');
    if (equals != std::string::npos) {
      result[item.substr(0, equals)] = item.substr(equals + 1);
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return result;
}

constexpr int kSpatialPanelCount = 5;
constexpr int kHeaderIndex = 0;
constexpr int kNavigationIndex = 1;
constexpr int kContextIndex = 3;
constexpr double kTimelineFitWidth = 6.0;
constexpr int64_t kTimelineLiveCutoffMs = 60 * 1000;
constexpr int kTimelineMaxEvents = 256;
constexpr std::size_t kMaxPanelObjects = 24;

// P8.2: a killed child stays a zombie until reaped, and kill(pid, 0) still
// succeeds for it. Check the /proc state so an abruptly-exited process is
// reported as dead (Crashed) instead of running.
bool process_is_alive(pid_t pid) {
  if (pid <= 0) {
    return false;
  }
  if (::kill(pid, 0) != 0) {
    return false;
  }
  char path[64];
  std::snprintf(path, sizeof(path), "/proc/%d/stat", static_cast<int>(pid));
  FILE* stat = std::fopen(path, "r");
  if (stat == nullptr) {
    return false;
  }
  char buffer[256];
  bool alive = true;
  if (std::fgets(buffer, sizeof(buffer), stat) != nullptr) {
    const char* close = std::strrchr(buffer, ')');
    if (close != nullptr && close[1] == ' ') {
      const char state = close[2];
      alive = state != 'Z' && state != 'X';
    }
  }
  std::fclose(stat);
  return alive;
}

struct PanelCamera {
  double fit_width;
  double half_angle_deg;
  double pitch;
  double yaw;
  double speed;
  double target[3];
};

// Distinct framing per region. A fixed horizontal half-angle keeps object
// scale stable across very wide and very narrow regions; fit_width controls
// how much world width must stay visible.
PanelCamera kPanelCameras[kSpatialPanelCount] = {
    {9.0, 35.0, 0.18, 0.7, 0.05, {0.0, 0.03, 0.0}},
    {1.35, 38.0, 0.42, 0.60, 0.12, {0.0, 0.00, 0.0}},
    {6.0, 34.0, 0.58, 0.48, 0.06, {0.0, 0.15, 0.0}},
    {1.15, 38.0, 0.30, -0.55, 0.14, {0.0, 0.00, 0.0}},
    {6.0, 34.0, 0.80, 0.22, 0.10, {0.0, 0.20, 0.0}},
};

constexpr double kPanelBaseSpeed[kSpatialPanelCount] = {0.05, 0.12, 0.06,
                                                         0.14, 0.10};

std::string panel_label(int index) {
  switch (index) {
    case 0:
      return "状态";
    case 1:
      return "导航";
    case 2:
      return "应用工作区";
    case 3:
      return "上下文";
    case 4:
      return "时间轴";
    default:
      return "区域";
  }
}

void place_camera(graphics3d::Camera& camera, const PanelCamera& params,
                  double time_seconds) {
  const double yaw = params.yaw + time_seconds * params.speed;
  const double half_angle =
      params.half_angle_deg * static_cast<double>(M_PI) / 180.0;
  const double radius = params.fit_width / std::tan(half_angle);
  const double horizontal = radius * std::cos(params.pitch);
  camera.set_target({params.target[0], params.target[1], params.target[2]});
  camera.set_position({params.target[0] + horizontal * std::cos(yaw),
                       params.target[1] + radius * std::sin(params.pitch),
                       params.target[2] + horizontal * std::sin(yaw)});
}

}  // namespace

LoomDesktop::LoomDesktop(const DesktopConfig& config, Logging* logger)
    : display_(), title_(config.display_name.empty() ? "loom" : config.display_name),
      logger_(logger), ui_thread_id_(std::this_thread::get_id()) {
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
  // auto mode: per design docs, geometric fullscreen is used only when there
  // is no EWMH-aware window manager (no-WM startx sessions); when an EWMH-aware
  // WM/compositor is present, fall back to widget mode (plain mapped client
  // sized to the monitor). Forcing the main window through a geometry configure
  // under such a WM can be rejected, and the failed configure then cascades to
  // embedded-app rendering (invalid pixmap -> BadDrawable -> segfault).
  if (fullscreen_mode_ == "auto" && wm_info_.ewmh_supported()) {
    fullscreen_mode_ = "widget";
  }
  logger_ = logger;
  {
    const int64_t now_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count();
    session_id_ = "session-" + std::to_string(now_ms);
  }
}

LoomDesktop::~LoomDesktop() {
  record_event("desktop.shutdown", "reason=desktop destructor");
  process_pending_application_actions();
  stop_scheduler();
  monitor_running_ = false;
  if (monitor_thread_.joinable()) {
    monitor_thread_.join();
  }
  if (application_host_) {
    application_host_.reset();
  }
  if (window_manager_) {
    window_manager_->shutdown();
    window_manager_.reset();
  }
  window_manager_acquired_ = false;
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
                         &changes) == 0) {
      if (logger_) {
        logger_->warn(std::string("widget mode: main window configure failed "
                                   "(x error serial=") +
                      std::to_string(x11::last_x_error_serial()));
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
                       &changes) == 0) {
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



// Index of the central (application-host) layout container.
constexpr int kCentralIndex = 2;

void LoomDesktop::create_layout() {
  Display* dpy = display_.display();
  int screen = display_.screen();
  // A main window rebuild resets embedded targets so no stale reattach uses
  // destroyed X11 resources. First detach any tracked embedded target back to
  // the root (abnormal exit / window replaced) so no stale child remains.
  for (uint64_t target : embedded_targets_) {
    if (target != None) {
      loom::x11::ReparentEngine reparent(display_);
      reparent.detach_to_root(target);
    }
  }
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
  // Fullscreen is always applied as an ordinary mapped window sized to the
  // monitor area (geometry configure + border_width=0 + pointer focus), never
  // via override-redirect: override-redirect windows reject geometry
  // configure (Xlib BadMatch) and would only fake fullscreen, which the
  // requirements forbid. The result works identically in classic WM and
  // startx/no-WM sessions. Never use a fixed 1920x1080.
  bool fullscreen_override = false;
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
  for (const auto& entry : board_sizes_) {
    if (entry.first == "center") {
      continue;
    }
    layout_engine_.adjust_region(entry.first, entry.second);
  }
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

  // Initialize the standalone window manager only after the desktop's own
  // main window and layout containers exist. This avoids managing Loom's own
  // shell windows as external clients while still owning the root redirect
  // before any application window is mapped.
  window_manager_ = std::make_unique<WindowManager>(display_, main_window_id_);
  window_manager_->set_host_window(layout_[kCentralIndex].window);
  std::string wm_error;
  if (!window_manager_->initialize(&wm_error)) {
    if (logger_ != nullptr) {
      logger_->error("window manager initialization failed: " + wm_error);
    }
    throw std::runtime_error("cannot become window manager: " + wm_error);
  }
  window_manager_acquired_ = window_manager_->owns_redirect();
  application_host_ =
      std::make_unique<ApplicationHost>(display_, *window_manager_,
                                        application_registry_);
  wm_info_ = x11::WmDetector(display_).info();
  if (logger_ != nullptr) {
    logger_->info("window manager: standalone WM initialized");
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
  record_event("desktop.started",
               "layout=5 regions=5 size=" + std::to_string(screen_w) + "x" +
                   std::to_string(screen_h));
  install_shortcut_grabs();
}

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
    if (layout_engine_.find(kEngineRegionNames[i]) == nullptr) {
      continue;
    }
    const graphics::RegionRect& rect =
        *layout_engine_.find(kEngineRegionNames[i]);
    if (rect.w != container.w || rect.h != container.h || rect.x != container.x ||
        rect.y != container.y) {
      // X11 resource safety: keep region child windows in sync with the
      // layout engine; only resize, never destroy (RAII owns destruction).
      XWindowChanges changes;
      changes.width = static_cast<int>(rect.w);
      changes.height = static_cast<int>(rect.h);
      if (XConfigureWindow(dpy, container.window, CWWidth | CWHeight, &changes) == 0) {
          if (logger_) {
            logger_->warn(std::string("layout child sync failed: ") + kLayoutNames[i]);
          }
      }
      // Move the child (a child of the main window) to the layout rect.
      if (XMoveWindow(dpy, container.window, static_cast<int>(rect.x),
                      static_cast<int>(rect.y)) == 0) {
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
  sync_spatial_panels();
}

void LoomDesktop::destroy_layout_containers() {
  Display* dpy = display_.display();
  // GLX panel windows are children of the region containers; release their
  // contexts/windows first so no X resource outlives its parent.
  destroy_spatial_panels();
  // Embedded targets owned by the central container are detached back to the
  // root before the containers are destroyed, so no stale child remains.
  for (uint64_t target : embedded_targets_) {
    if (target != None) {
      loom::x11::ReparentEngine reparent(display_);
      reparent.detach_to_root(target);
    }
  }
  // Destroy the layout region child windows (X11 resource safety: these are
  // desktop-owned; no other module references them after this call).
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

namespace {

std::string engine_region_name(const std::string& name) {
  for (int i = 0; i < 5; ++i) {
    if (name == kLayoutNames[i]) {
      return kEngineRegionNames[i];
    }
  }
  return name;
}

int board_region_index(const std::string& name) {
  if (name == "left" || name == "navigation") return kNavigationIndex;
  if (name == "right" || name == "context") return kContextIndex;
  if (name == "top" || name == "header") return kHeaderIndex;
  if (name == "bottom" || name == "timeline") return kTimelineIndex;
  if (name == "center" || name == "central") return kCentralIndex;
  return -1;
}

bool board_region_horizontal(int index) {
  return index == kNavigationIndex || index == kContextIndex ||
         index == kCentralIndex;
}

int board_region_default_size(int index) {
  return graphics::LayoutEngine::default_size(kEngineRegionNames[index]);
}

}  // namespace

bool LoomDesktop::restore_layout_region(const std::string& name) {
  if (!layout_engine_.restore_region(engine_region_name(name))) {
    return false;
  }
  layout_engine_.resize(tracked_main_w_, tracked_main_h_);
  sync_layout_children();
  return true;
}

bool LoomDesktop::adjust_layout_region(const std::string& name, int size) {
  if (!layout_engine_.adjust_region(engine_region_name(name), size)) {
    return false;
  }
  layout_engine_.resize(tracked_main_w_, tracked_main_h_);
  sync_layout_children();
  sync_embedded_applications();
  record_event("desktop.layout.changed",
               "region=" + name + " size=" + std::to_string(size));
  return true;
}

void LoomDesktop::application_rect(int& x, int& y, int& w, int& h) const {
  const LayoutContainer& central = layout_[dock_host_];
  const bool full = central_span_ == "full";
  int title_h = full ? 0 : std::min(26, std::max(14, central.h / 12));
  const int margin_left = full ? 6 : 12;
  const int margin_right = full ? 6 : std::max(120, central.w / 6);
  const int margin_bottom = full ? 6 : 46;
  int app_x = margin_left;
  int app_y = title_h + (full ? 6 : 8);
  int app_w = central.w - margin_left - margin_right;
  int app_h = central.h - app_y - margin_bottom;
  if (app_w < 80) {
    app_w = std::max(40, central.w - 24);
    app_x = 12;
  }
  if (app_h < 40) {
    app_h = std::max(24, central.h - app_y - 8);
  }
  x = app_x;
  y = app_y;
  w = std::max(1, app_w);
  h = std::max(1, app_h);
}

bool LoomDesktop::make_label_texture(const std::string& label,
                                     std::vector<uint8_t>& rgba, int& width,
                                     int& height) {
  PangoFontDescription* font = pango_font_description_new();
  if (font == nullptr) {
    return false;
  }
  pango_font_description_set_family(font, "Noto Sans CJK SC");
  pango_font_description_set_size(font, font_size_ * PANGO_SCALE);

  cairo_surface_t* measure =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
  cairo_t* measure_cr = cairo_create(measure);
  PangoLayout* layout = pango_cairo_create_layout(measure_cr);
  pango_layout_set_font_description(layout, font);
  pango_layout_set_text(layout, label.c_str(), -1);
  int text_w = 0;
  int text_h = 0;
  pango_layout_get_pixel_size(layout, &text_w, &text_h);
  g_object_unref(layout);
  cairo_destroy(measure_cr);
  cairo_surface_destroy(measure);

  const int padding = 6;
  width = std::max(1, text_w + padding * 2);
  height = std::max(1, text_h + padding * 2);
  cairo_surface_t* surface =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
  if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
    pango_font_description_free(font);
    return false;
  }
  cairo_t* cr = cairo_create(surface);
  cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
  cairo_paint(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
  cairo_set_source_rgb(cr, 0.94, 0.96, 1.0);
  cairo_move_to(cr, padding, padding);
  layout = pango_cairo_create_layout(cr);
  pango_layout_set_font_description(layout, font);
  pango_layout_set_text(layout, label.c_str(), -1);
  pango_cairo_show_layout(cr, layout);
  cairo_surface_flush(surface);

  const uint8_t* pixels = cairo_image_surface_get_data(surface);
  const int stride = cairo_image_surface_get_stride(surface);
  rgba.assign(static_cast<size_t>(width) * height * 4, 0);
  for (int row = 0; row < height; ++row) {
    const uint8_t* source = pixels + row * stride;
    for (int col = 0; col < width; ++col) {
      // Cairo ARGB32 is little-endian BGRA and premultiplied.
      const uint8_t blue = source[col * 4 + 0];
      const uint8_t green = source[col * 4 + 1];
      const uint8_t red = source[col * 4 + 2];
      const uint8_t alpha = source[col * 4 + 3];
      uint8_t* out = &rgba[(static_cast<size_t>(row) * width + col) * 4];
      if (alpha == 0) {
        out[0] = 0;
        out[1] = 0;
        out[2] = 0;
        out[3] = 0;
      } else {
        out[0] = static_cast<uint8_t>(red * 255 / alpha);
        out[1] = static_cast<uint8_t>(green * 255 / alpha);
        out[2] = static_cast<uint8_t>(blue * 255 / alpha);
        out[3] = alpha;
      }
    }
  }
  g_object_unref(layout);
  cairo_destroy(cr);
  cairo_surface_destroy(surface);
  pango_font_description_free(font);
  return true;
}

bool LoomDesktop::measure_text_block(
    const std::vector<std::string>& lines, int max_text_w,
    std::vector<int>& line_heights, int& max_w, int& total_h) const {
  PangoFontDescription* font = pango_font_description_new();
  if (font == nullptr) {
    return false;
  }
  pango_font_description_set_family(font, "Noto Sans CJK SC");
  pango_font_description_set_size(font, font_size_ * PANGO_SCALE);

  cairo_surface_t* measure =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
  cairo_t* measure_cr = cairo_create(measure);
  PangoLayout* layout = pango_cairo_create_layout(measure_cr);
  pango_layout_set_font_description(layout, font);
  pango_layout_set_width(layout, max_text_w * PANGO_SCALE);
  pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);

  line_heights.reserve(lines.size());
  max_w = 0;
  total_h = kTextBlockPadding * 2;
  for (const std::string& line : lines) {
    pango_layout_set_text(layout, line.c_str(), -1);
    int text_w = 0;
    int text_h = 0;
    pango_layout_get_pixel_size(layout, &text_w, &text_h);
    max_w = std::max(max_w, text_w);
    line_heights.push_back(text_h);
    total_h += text_h;
    if (&line != &lines.back()) {
      total_h += kTextBlockLineGap;
    }
  }
  g_object_unref(layout);
  cairo_destroy(measure_cr);
  cairo_surface_destroy(measure);
  return true;
}

bool LoomDesktop::make_text_block_texture(
    const std::vector<std::string>& lines, std::vector<uint8_t>& rgba,
    int& width, int& height, int max_text_w) {
  std::vector<int> line_heights;
  int max_w = 0;
  int total_h = 0;
  if (!measure_text_block(lines, max_text_w, line_heights, max_w, total_h)) {
    return false;
  }

  width = std::max(1, max_w + kTextBlockPadding * 2);
  height = std::max(1, total_h);

  cairo_surface_t* surface =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
  if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
    return false;
  }
  cairo_t* cr = cairo_create(surface);
  cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
  cairo_paint(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
  cairo_set_source_rgb(cr, 0.94, 0.96, 1.0);
  PangoLayout* layout = pango_cairo_create_layout(cr);
  PangoFontDescription* font = pango_font_description_new();
  pango_font_description_set_family(font, "Noto Sans CJK SC");
  pango_font_description_set_size(font, font_size_ * PANGO_SCALE);
  pango_layout_set_font_description(layout, font);
  pango_layout_set_width(layout, max_text_w * PANGO_SCALE);
  pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
  int y = kTextBlockPadding;
  for (std::size_t index = 0; index < lines.size(); ++index) {
    pango_layout_set_text(layout, lines[index].c_str(), -1);
    cairo_move_to(cr, kTextBlockPadding, static_cast<double>(y));
    pango_cairo_show_layout(cr, layout);
    y += line_heights[index] + kTextBlockLineGap;
  }
  cairo_surface_flush(surface);

  const uint8_t* pixels = cairo_image_surface_get_data(surface);
  const int stride = cairo_image_surface_get_stride(surface);
  rgba.assign(static_cast<size_t>(width) * height * 4, 0);
  for (int row = 0; row < height; ++row) {
    const uint8_t* source = pixels + row * stride;
    for (int col = 0; col < width; ++col) {
      const uint8_t blue = source[col * 4 + 0];
      const uint8_t green = source[col * 4 + 1];
      const uint8_t red = source[col * 4 + 2];
      const uint8_t alpha = source[col * 4 + 3];
      uint8_t* out = &rgba[(static_cast<size_t>(row) * width + col) * 4];
      if (alpha == 0) {
        out[0] = 0;
        out[1] = 0;
        out[2] = 0;
        out[3] = 0;
      } else {
        out[0] = static_cast<uint8_t>(red * 255 / alpha);
        out[1] = static_cast<uint8_t>(green * 255 / alpha);
        out[2] = static_cast<uint8_t>(blue * 255 / alpha);
        out[3] = alpha;
      }
    }
  }
  g_object_unref(layout);
  cairo_destroy(cr);
  cairo_surface_destroy(surface);
  pango_font_description_free(font);
  return true;
}

void LoomDesktop::build_panel_scene(int index, graphics3d::Scene& scene,
                                    graphics3d::Camera& camera) {
  switch (index) {
    case 0: {
      scene.set_bounds(-5.0, 5.0, -1.4, 1.4);
      for (int i = 0; i < 8; ++i) {
        const double x = -5.25 + i * 1.5;
        const double z = (i % 2 == 0) ? -0.35 : 0.35;
        // The header strip is only ~28px tall: a flat status band keeps the
        // blocks inside the very narrow vertical field of view.
        scene.add_node(make_spatial_node(std::to_string(i), i % 3, x, 0.06,
                                         z, 0.55, 0.08, 0.45));
        if (i > 0) {
          scene.set_connection(i - 1, i);
        }
      }
      break;
    }
    case 1: {
      scene.set_bounds(-3.0, 3.0, -3.0, 3.0);
      scene.add_node(make_spatial_node("0", 0, 0.0, 0.0, 0.0, 0.80, 0.80,
                                       0.80));
      for (int i = 1; i <= 8; ++i) {
        const double angle = (i - 1) * 2.399963;
        const double x = 0.55 * std::cos(angle);
        const double z = 0.55 * std::sin(angle);
        const double y = -2.2 + (i - 1) * 0.63;
        scene.add_node(make_spatial_node(std::to_string(i), i % 3, x, y, z,
                                         0.45, 0.45, 0.45));
        scene.set_connection(0, i);
      }
      break;
    }
    case 2: {
      scene.set_bounds(-6.0, 6.0, -4.0, 4.0);
      for (int i = 0; i < 6; ++i) {
        scene.add_node(make_spatial_node(
            std::to_string(i), i % 3, -4.5 + i * 1.8, 0.35, -2.2, 1.10, 0.70,
            0.70));
      }
      for (int i = 0; i < 3; ++i) {
        scene.add_node(make_spatial_node(
            std::to_string(6 + i), (i + 1) % 3, 4.6, 0.45 + i * 0.55,
            -1.2 + i * 1.1, 0.90, 1.00, 0.90));
      }
      for (int i = 1; i < 6; ++i) {
        scene.set_connection(i - 1, i);
      }
      break;
    }
    case 3: {
      scene.set_bounds(-3.0, 3.0, -3.0, 3.0);
      for (int i = 0; i < 10; ++i) {
        const double angle = i * 2.399963;
        const double y = -2.1 + i * 0.47;
        scene.add_node(make_spatial_node(
            std::to_string(i), i % 3, 0.65 * std::cos(angle), y,
            0.65 * std::sin(angle), 0.42, 0.42, 0.42));
        if (i > 0) {
          scene.set_connection(i - 1, i);
        }
      }
      scene.add_node(make_spatial_node("10", 2, 0.0, 0.0, 0.0, 0.80, 0.80,
                                       0.80));
      for (int i = 0; i < 10; i += 2) {
        scene.set_connection(10, i);
      }
      break;
    }
    case 4:
    default: {
      scene.set_bounds(-6.0, 6.0, -1.2, 1.2);
      for (int i = 0; i < 12; ++i) {
        const double x = -5.5 + i * 1.0;
        const double height = 0.8 + 0.55 * std::sin(i * 0.9);
        scene.add_node(make_spatial_node(
            std::to_string(i), i % 3, x, height / 2.0, 0.0, 0.35, height,
            0.35));
        if (i > 0) {
          scene.set_connection(i - 1, i);
        }
      }
      scene.add_node(make_spatial_node("12", 2, 0.0, 1.2, 0.0, 0.10, 2.4,
                                       0.10));
      break;
    }
  }
  const PanelCamera& params = kPanelCameras[index];
  camera.set_target({params.target[0], params.target[1], params.target[2]});
  const double half_angle =
      params.half_angle_deg * static_cast<double>(M_PI) / 180.0;
  const double radius = params.fit_width / std::tan(half_angle);
  camera.set_position({params.target[0] + radius * std::cos(params.yaw),
                       params.target[1] + radius * 0.55,
                       params.target[2] + radius * std::sin(params.yaw)});
}

void LoomDesktop::update_panel_scene(int index, double time_seconds) {
  if (index < 0 || index >= static_cast<int>(spatial_panels_.size())) {
    return;
  }
  SpatialPanelState& panel = spatial_panels_[index];
  if (!panel.enabled) {
    return;
  }
  const double speed = kPanelCameras[index].speed;
  const bool animate = index == kHeaderIndex && speed > 0.0;
  // ADR-0008: the timeline scene is rebuilt from event data; its nodes must
  // not be animated here. Only the header keeps a subtle status animation.
  if (animate) {
    for (size_t node_index = 0; node_index < panel.scene.nodes().size();
         ++node_index) {
      const std::string id = panel.scene.nodes()[node_index].spec.id;
      const int numeric_id = std::atoi(id.c_str());
      panel.scene.set_node_rotation(
          numeric_id, 0.0,
          time_seconds * (0.4 + speed) + numeric_id * 0.35, 0.0);
      panel.scene.set_node_position(
          numeric_id, panel.scene.nodes()[node_index].spec.position[0],
          0.32 + 0.10 * std::sin(time_seconds * 2.0 + numeric_id),
          panel.scene.nodes()[node_index].spec.position[2]);
    }
  }
  XWindowAttributes attrs;
  double aspect = 1.0;
  if (XGetWindowAttributes(display_.display(), panel.renderer->window(),
                           &attrs) != 0 &&
      attrs.height > 0) {
    aspect = static_cast<double>(attrs.width) /
             static_cast<double>(attrs.height);
  }
  const double half_angle =
      kPanelCameras[index].half_angle_deg * static_cast<double>(M_PI) / 180.0;
  const double vertical_fov =
      2.0 * std::atan(std::tan(half_angle) / aspect) * 180.0 /
      static_cast<double>(M_PI);
  panel.camera.set_fov_deg(static_cast<float>(vertical_fov));
  if (!panel.camera_user_controlled) {
    place_camera(panel.camera, kPanelCameras[index], time_seconds);
  }
}

void LoomDesktop::init_spatial_panels() {
  destroy_spatial_panels();
  const char* disabled = std::getenv("LOOM_SPATIAL");
  if (disabled != nullptr &&
      (std::strcmp(disabled, "0") == 0 || std::strcmp(disabled, "off") == 0)) {
    if (logger_) {
      logger_->info("spatial panels disabled by LOOM_SPATIAL");
    }
    return;
  }

  spatial_panels_.clear();
  spatial_panels_.reserve(kSpatialPanelCount);
  int successful = 0;
  std::string first_gl_info;
  for (int index = 0; index < kSpatialPanelCount; ++index) {
    SpatialPanelState panel;
    panel.region_index = index;
    panel.renderer = std::make_unique<graphics3d::SpatialRenderer>();
    build_panel_scene(index, panel.scene, panel.camera);
    panel.camera_theta_x = kPanelCameras[index].pitch;
    panel.camera_theta_y = kPanelCameras[index].yaw;
    const std::string label = panel_label(index);
    std::vector<uint8_t> label_rgba;
    int label_w = 0;
    int label_h = 0;
    if (make_label_texture(label, label_rgba, label_w, label_h)) {
      panel.renderer->set_hud_texture(label_rgba.data(), label_w, label_h);
    }
    // ADR-0007 pause: the central host stays free of GLX children so external
    // clients are the only windows in the central stacking order. Left/top/
    // bottom keep the Cairo fallback until Emacs menus and a GTK dialog have
    // been validated with the real embedding path.
    if (index == kCentralIndex) {
      spatial_panels_.push_back(std::move(panel));
      continue;
    }
    const LayoutContainer& container = layout_[index];
    if (container.window == None || container.w <= 2 || container.h <= 2) {
      spatial_panels_.push_back(std::move(panel));
      continue;
    }
    if (!panel.renderer->create_child(display_, container.window,
                                      container.w - 2, container.h - 2,
                                      label)) {
      if (logger_) {
        logger_->warn("spatial panel init failed for " + label + ": " +
                      panel.renderer->context().last_init_error());
      }
      spatial_panels_.push_back(std::move(panel));
      continue;
    }
    panel.enabled = true;
    ++successful;
    // ADR-0008: the timeline panel accepts pointer/keyboard interaction.
    XSelectInput(display_.display(), panel.renderer->window(),
                 ExposureMask | ButtonPressMask | ButtonReleaseMask |
                     PointerMotionMask | KeyPressMask);
    if (first_gl_info.empty()) {
      first_gl_info = panel.renderer->version_info();
    }
    spatial_panels_.push_back(std::move(panel));
  }
  spatial_enabled_ = successful > 0;
  spatial_start_time_ = std::chrono::steady_clock::now();
  apply_theme(theme_);
  apply_color_overrides();
  // The central workspace gets an animated border so its extent stays
  // visible even while an embedded application covers most of the region.
  if (spatial_panels_.size() > kCentralIndex &&
      spatial_panels_[kCentralIndex].enabled) {
    spatial_panels_[kCentralIndex].renderer->set_border_enabled(true);
  }
  if (spatial_panels_.size() > kTimelineIndex &&
      spatial_panels_[kTimelineIndex].enabled) {
    // The timeline is a flat information surface: hide the 3D floor, axes
    // and node columns so text and markers stay readable.
    spatial_panels_[kTimelineIndex].renderer->set_decorations_enabled(false);
    refresh_timeline_panel(true);
  }
  if (logger_) {
    logger_->info("spatial panels: " + std::to_string(successful) + "/" +
                  std::to_string(kSpatialPanelCount) + " active; " +
                  first_gl_info);
  }
}

void LoomDesktop::set_event_store(loom::platform::EventStore* store) {
  event_store_ = store;
  if (application_registry_ != nullptr) {
    application_registry_->set_event_store(event_store_);
  }
  restore_app_runs();
}

void LoomDesktop::restore_app_runs() {
  app_runs_.clear();
  if (event_store_ == nullptr) {
    return;
  }
  std::vector<loom::platform::EventEnvelope> events;
  // P8.2: recover every persisted lifecycle event (not a fixed count) so
  // long histories and repeated launches are restored completely.
  event_store_->load_events_range(0, 9223372036854775807LL, events,
                                  "app.lifecycle");
  std::sort(events.begin(), events.end(),
            [](const loom::platform::EventEnvelope& a,
               const loom::platform::EventEnvelope& b) {
              return a.occurred_at_ms < b.occurred_at_ms;
            });
  const int64_t now_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count();
  for (const loom::platform::EventEnvelope& event : events) {
    if (event.event_type != "app.lifecycle") {
      continue;
    }
    const std::string activity_id = payload_field(event.payload, "activity_id");
    const std::string app = payload_field(event.payload, "app");
    const std::string status = payload_field(event.payload, "status");
    const std::string reason = payload_field(event.payload, "reason");
    const std::string pid_text = payload_field(event.payload, "pid");
    const std::string window_text = payload_field(event.payload, "window");
    const std::string session = payload_field(event.payload, "session");
    if (activity_id.empty()) {
      continue;
    }
    AppRun* run = nullptr;
    for (AppRun& existing : app_runs_) {
      if (existing.activity_id == activity_id) {
        run = &existing;
        break;
      }
    }
    if (run == nullptr && event.payload.rfind("start", 0) == 0) {
      AppRun created;
      created.activity_id = activity_id;
      created.application_id = app;
      created.label = app;
      created.pid = static_cast<pid_t>(std::atol(pid_text.c_str()));
      created.window_id = static_cast<uint64_t>(
          std::strtoull(window_text.c_str(), nullptr, 10));
      created.start_ms = event.occurred_at_ms;
      created.end_ms = 0;
      created.status = status.empty() ? "Starting" : status;
      created.session_id = session;
      created.correlation_id = activity_id;
      app_runs_.push_back(created);
      continue;
    }
    if (run != nullptr && event.payload.rfind("end", 0) == 0) {
      run->end_ms = event.occurred_at_ms;
      run->status = status.empty() ? "Exited" : status;
      run->exit_reason = reason;
    }
  }
  // Reconcile still-open intervals: a run whose process is gone was closed
  // abnormally (crash), otherwise it is still running.
  for (AppRun& run : app_runs_) {
    if (run.end_ms != 0) {
      continue;
    }
    const bool alive = process_is_alive(run.pid);
    if (!alive) {
      run.end_ms = now_ms;
      run.status = "Crashed";
      run.exit_reason = "process gone";
    }
  }
}

namespace {
Window parent_of(Display* display, Window window) {
  Window root = None;
  Window parent = None;
  Window* children = nullptr;
  unsigned int child_count = 0;
  if (window == None ||
      XQueryTree(display, window, &root, &parent, &children, &child_count) == 0) {
    return None;
  }
  if (children != nullptr) {
    XFree(children);
  }
  return parent;
}
}  // namespace

void LoomDesktop::poll_embedded_windows() {
  if (embedded_pids_.empty()) {
    return;
  }
  std::vector<loom::x11::WindowInfo> windows;
  if (window_manager_ != nullptr) {
    for (Window client : window_manager_->registry().clients()) {
      XWindowAttributes attributes{};
      if (!XGetWindowAttributes(display_.display(), client, &attributes)) {
        continue;
      }
      loom::x11::WindowInfo info;
      info.window = client;
      info.parent = parent_of(display_.display(), client);
      info.is_viewable = attributes.map_state == IsViewable;
      info.x = attributes.x;
      info.y = attributes.y;
      info.width = static_cast<unsigned int>(attributes.width);
      info.height = static_cast<unsigned int>(attributes.height);
      info.override_redirect = attributes.override_redirect != 0;
      if (const auto* managed = window_manager_->registry().find(client)) {
        info.name = managed->title;
        info.wm_class = managed->wm_class;
        info.pid = static_cast<unsigned long>(managed->pid);
      }
      windows.push_back(info);
    }
  } else {
    loom::x11::WindowDiscoverer discoverer(display_);
    windows = discoverer.discover();
  }

  // Collect the windows already represented by an activity interval.
  std::vector<uint64_t> known_windows;
  for (const AppRun& run : app_runs_) {
    if (run.window_id != 0) {
      known_windows.push_back(run.window_id);
    }
  }

  // Window-level multi-instance: a single process may map several top-level
  // windows (e.g. an editor opening a second document). Record an extra
  // activity interval for each newly seen window of a tracked PID.
  for (const auto& entry : embedded_pids_) {
    const pid_t pid = entry.second;
    if (pid <= 0) {
      continue;
    }
    std::string label;
    for (const AppRun& run : app_runs_) {
      if (run.pid == pid) {
        label = run.label;
        break;
      }
    }
    if (label.empty()) {
      continue;
    }
    for (const auto& info : windows) {
      if (info.pid != static_cast<unsigned long>(pid) || !info.is_viewable) {
        continue;
      }
      const uint64_t window = static_cast<uint64_t>(info.window);
      bool already_tracked = false;
      for (uint64_t known : known_windows) {
        if (known == window) {
          already_tracked = true;
          break;
        }
      }
      if (already_tracked) {
        continue;
      }
      const int64_t start_ms =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count();
      AppRun run;
      run.activity_id = "act-" + std::to_string(start_ms) + "-" +
                        std::to_string(++event_counter_);
      run.application_id = label;
      run.label = label;
      run.pid = pid;
      run.window_id = window;
      run.start_ms = start_ms;
      run.end_ms = 0;
      run.status = "Running";
      run.session_id = session_id_;
      run.correlation_id = run.activity_id;
      app_runs_.push_back(run);
      known_windows.push_back(window);
      record_event("app.lifecycle",
                   "start activity_id=" + run.activity_id + " app=" + label +
                       " pid=" + std::to_string(pid) +
                       " window=" + std::to_string(window) +
                       " session=" + session_id_ + " app_id=" + label +
                       " corr=" + run.correlation_id + " status=Running");
      if (application_registry_ != nullptr) {
        application_registry_->record_window(label, window, pid);
        application_registry_->update_state(
            label, loom::integration::ApplicationState::Running, "window mapped");
      }
    }
  }
}

int LoomDesktop::spatial_panel_for_window(Window window) const {
  for (size_t index = 0; index < spatial_panels_.size(); ++index) {
    const SpatialPanelState& panel = spatial_panels_[index];
    if (panel.enabled && panel.renderer != nullptr &&
        panel.renderer->window() == window) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

void LoomDesktop::handle_spatial_event(XEvent& event) {
  const int panel_index = spatial_panel_for_window(event.xany.window);
  if (panel_index < 0 ||
      panel_index >= static_cast<int>(spatial_panels_.size())) {
    return;
  }
  SpatialPanelState& panel = spatial_panels_[panel_index];
  if (!panel.enabled || panel.renderer == nullptr) {
    return;
  }
  if (panel_index != kTimelineIndex) {
    XWindowAttributes attrs = {};
    if (XGetWindowAttributes(display_.display(), event.xany.window, &attrs) == 0 ||
        attrs.width <= 0 || attrs.height <= 0) {
      return;
    }
    auto pick = [&](int x, int y) -> std::string {
      const float ndc_x = 2.0f * static_cast<float>(x) / attrs.width - 1.0f;
      const float ndc_y = 1.0f - 2.0f * static_cast<float>(y) / attrs.height;
      std::string picked;
      static const std::vector<std::string> kSkipIds = {"app", "sel"};
      if (!panel.renderer->pick_node_in(panel.camera, panel.scene, ndc_x, ndc_y,
                                        picked, kSkipIds) ||
          picked.empty()) {
        return std::string();
      }
      return picked;
    };
    auto emit_camera = [&](const char* type, int dx, int dy,
                           const char* factor = "") {
      if (operations_ == nullptr) return;
      loom::interaction::Operation op;
      op.type = type;
      op.origin = loom::interaction::OperationOrigin::Mouse;
      op.operation_id = std::string(type) + "-" +
                        std::to_string(++event_counter_);
      op.idempotency_key = op.operation_id;
      op.params["panel"] = std::to_string(panel_index);
      op.params["dx"] = std::to_string(dx);
      op.params["dy"] = std::to_string(dy);
      if (factor != nullptr && factor[0] != '\0') {
        op.params["factor"] = factor;
      }
      operations_->execute(op);
    };

    if (event.type == ButtonPress) {
      if (event.xbutton.button == Button4 ||
          event.xbutton.button == Button5) {
        emit_camera("camera_zoom", 0, 0,
                    event.xbutton.button == Button4 ? "0.8" : "1.25");
        return;
      }
      const std::string picked = pick(event.xbutton.x, event.xbutton.y);
      if (event.xbutton.button == Button3 &&
          (event.xbutton.state & ShiftMask) && !picked.empty() &&
          !selected_object_id_.empty() && picked != selected_object_id_ &&
          operations_ != nullptr) {
        loom::interaction::Operation op;
        op.type = "link_objects";
        op.origin = loom::interaction::OperationOrigin::Mouse;
        op.operation_id = "link-objects-" + std::to_string(++event_counter_);
        op.idempotency_key = op.operation_id;
        op.params["from"] = selected_object_id_;
        op.params["to"] = picked;
        op.params["relation"] = "spatial";
        operations_->execute(op);
        return;
      }
      if (event.xbutton.button == Button1 && !picked.empty()) {
        panel.dragging_object = true;
        panel.moved = false;
        panel.drag_object_id = picked;
        panel.down_x = event.xbutton.x;
        panel.down_y = event.xbutton.y;
        panel.drag_last_x = event.xbutton.x;
        panel.drag_last_y = event.xbutton.y;
      } else if (event.xbutton.button == Button1 ||
                 event.xbutton.button == Button3) {
        panel.dragging_camera = true;
        panel.moved = false;
        panel.down_x = event.xbutton.x;
        panel.down_y = event.xbutton.y;
        panel.drag_last_x = event.xbutton.x;
        panel.drag_last_y = event.xbutton.y;
      } else if (event.xbutton.button == Button2) {
        panel.panning_camera = true;
        panel.moved = false;
        panel.down_x = event.xbutton.x;
        panel.down_y = event.xbutton.y;
        panel.drag_last_x = event.xbutton.x;
        panel.drag_last_y = event.xbutton.y;
      }
      return;
    }

    if (event.type == MotionNotify) {
      const int dx = event.xmotion.x - panel.drag_last_x;
      const int dy = event.xmotion.y - panel.drag_last_y;
      if (std::abs(event.xmotion.x - panel.down_x) > 3 ||
          std::abs(event.xmotion.y - panel.down_y) > 3) {
        panel.moved = true;
      }
      if (panel.dragging_object) {
        const loom::graphics3d::ObjectSpec* spec = nullptr;
        for (const auto& node : panel.scene.nodes()) {
          if (node.spec.id == panel.drag_object_id) {
            spec = &node.spec;
            break;
          }
        }
        if (spec != nullptr) {
          panel.scene.set_node_position_by_id(
              panel.drag_object_id, spec->position[0] + dx * 0.01,
              spec->position[1] - dy * 0.01, spec->position[2]);
        }
      } else if (panel.dragging_camera) {
        emit_camera("camera_orbit", dx, dy);
      } else if (panel.panning_camera) {
        emit_camera("camera_pan", dx, dy);
      }
      panel.drag_last_x = event.xmotion.x;
      panel.drag_last_y = event.xmotion.y;
      return;
    }

    if (event.type == ButtonRelease &&
        (event.xbutton.button == Button1 ||
         event.xbutton.button == Button2 ||
         event.xbutton.button == Button3)) {
      if (panel.dragging_object && operations_ != nullptr) {
        const loom::graphics3d::ObjectSpec* spec = nullptr;
        for (const auto& node : panel.scene.nodes()) {
          if (node.spec.id == panel.drag_object_id) {
            spec = &node.spec;
            break;
          }
        }
        if (panel.moved && spec != nullptr) {
          loom::interaction::Operation op;
          op.type = "move_object";
          op.origin = loom::interaction::OperationOrigin::DragDrop;
          op.operation_id = "move-object-" + std::to_string(++event_counter_);
          op.idempotency_key = op.operation_id;
          op.params["object_id"] = panel.drag_object_id;
          op.params["x"] = std::to_string(spec->position[0]);
          op.params["y"] = std::to_string(spec->position[1]);
          op.params["z"] = std::to_string(spec->position[2]);
          operations_->execute(op);
        } else if (!panel.moved) {
          loom::interaction::Operation op;
          op.type = "select_object";
          op.origin = loom::interaction::OperationOrigin::Mouse;
          op.operation_id = "select-object-" + std::to_string(++event_counter_);
          op.idempotency_key = op.operation_id;
          op.params["object_id"] = panel.drag_object_id;
          operations_->execute(op);
        }
      }
      panel.dragging_object = false;
      panel.dragging_camera = false;
      panel.panning_camera = false;
      panel.drag_object_id.clear();
      return;
    }
    return;
  }

  XWindowAttributes attrs = {};
  const bool have_attrs =
      XGetWindowAttributes(display_.display(), event.xany.window, &attrs) != 0;
  const int window_width = have_attrs ? std::max(1, attrs.width) : 1;

  if (event.type == ButtonPress) {
    if (event.xbutton.button == Button4 || event.xbutton.button == Button5) {
      if (operations_ == nullptr) {
        return;
      }
      loom::interaction::Operation op;
      op.type = "timeline_zoom";
      op.origin = loom::interaction::OperationOrigin::Mouse;
      op.operation_id = "timeline-zoom-" + std::to_string(++event_counter_);
      op.idempotency_key = op.operation_id;
      op.params["factor"] =
          event.xbutton.button == Button4 ? "0.8" : "1.25";
      operations_->execute(op);
    } else if (event.xbutton.button == Button1) {
      timeline_.dragging = true;
      timeline_.moved = false;
      timeline_.down_x = event.xbutton.x;
      timeline_.down_y = event.xbutton.y;
      timeline_.drag_last_x = event.xbutton.x;
    }
    return;
  }

  if (event.type == MotionNotify && timeline_.dragging) {
    const int dx = event.xmotion.x - timeline_.drag_last_x;
    if (std::abs(event.xmotion.x - timeline_.down_x) > 3 ||
        std::abs(event.xmotion.y - timeline_.down_y) > 3) {
      timeline_.moved = true;
    }
    const double ms_per_pixel =
        static_cast<double>(timeline_.window_ms) / window_width;
    timeline_.center_ms -= static_cast<int64_t>(dx * ms_per_pixel);
    if (timeline_.replay) {
      timeline_.replay_cursor_ms = static_cast<double>(timeline_.center_ms);
    }
    timeline_.drag_last_x = event.xmotion.x;
    refresh_timeline_panel(true);
    return;
  }

  if (event.type == ButtonRelease && event.xbutton.button == Button1 &&
      timeline_.dragging) {
    timeline_.dragging = false;
    if (!timeline_.moved && have_attrs) {
      const double hit_x0 = 6.0 + 68.0;
      const double hit_x1 = std::max(1, attrs.width) - 6.0;
      const double hit_y0 = 6.0 + 30.0;
      const double hit_y1 = std::max(1, attrs.height) - 6.0 - 14.0;
      const double hit_lane_h =
          (hit_y1 - hit_y0) / std::max(1, timeline_.lane_count);
      // P8.5: hit-test activity intervals first (they are the primary
      // selectable objects), then fall back to event markers.
      std::size_t best_span = timeline_.spans.size();
      for (std::size_t index = 0; index < timeline_.spans.size(); ++index) {
        const TimelineViewState::SpanState& span = timeline_.spans[index];
        const double sx0 = hit_x0 + (hit_x1 - hit_x0) * span.x0;
        const double sx1 = hit_x0 + (hit_x1 - hit_x0) *
                                        std::max(span.x1, span.x0 + 0.01);
        const double sy =
            hit_y0 + hit_lane_h * (static_cast<double>(span.lane) + 0.5);
        const double half_h = std::max(6.0, hit_lane_h * 0.35);
        if (event.xbutton.x >= sx0 - 2.0 && event.xbutton.x <= sx1 + 2.0 &&
            std::abs(event.xbutton.y - sy) <= half_h) {
          best_span = index;
          break;
        }
      }
      if (best_span < timeline_.spans.size()) {
        const TimelineViewState::SpanState& span = timeline_.spans[best_span];
        timeline_.selected_interval_id = span.interval_id;
        timeline_.selected_event_id.clear();
        if (operations_ != nullptr) {
          loom::interaction::Operation op;
          op.type = "timeline_select_interval";
          op.origin = loom::interaction::OperationOrigin::Mouse;
          op.operation_id = "timeline-select-interval-" +
                            std::to_string(++event_counter_);
          op.idempotency_key = op.operation_id;
          op.params["interval_id"] = span.interval_id;
          op.params["activity_id"] = span.activity_id;
          op.params["source_type"] = span.source_type;
          operations_->execute(op);
        }
        update_timeline_hud();
        return;
      }
      std::size_t best = timeline_.marks.size();
      double best_distance = 12.0;
      for (std::size_t index = 0; index < timeline_.marks.size(); ++index) {
        const TimelineViewState::MarkState& mark = timeline_.marks[index];
        const double mx =
            hit_x0 + (hit_x1 - hit_x0) *
                         std::max(0.0, std::min(1.0, mark.x));
        const double stagger =
            (static_cast<int>(index % 3) - 1) * 3.0;
        const double my =
            hit_y0 + hit_lane_h * (static_cast<double>(mark.lane) + 0.5);
        const double hit_my = my + stagger;
        const double distance =
            std::hypot(event.xbutton.x - mx, event.xbutton.y - hit_my);
        if (distance < best_distance) {
          best_distance = distance;
          best = index;
        }
      }
      if (best < timeline_.marks.size() &&
          best < timeline_.events.size()) {
        if (operations_ != nullptr) {
          loom::interaction::Operation op;
          op.type = "timeline_select";
          op.origin = loom::interaction::OperationOrigin::Mouse;
          op.operation_id =
              "timeline-select-" + std::to_string(++event_counter_);
          op.idempotency_key = op.operation_id;
          op.params["event_id"] = timeline_.events[best].event_id;
          operations_->execute(op);
        }
      } else if (operations_ != nullptr) {
        loom::interaction::Operation op;
        op.type = "timeline_select";
        op.origin = loom::interaction::OperationOrigin::Mouse;
        op.operation_id = "timeline-select-" + std::to_string(++event_counter_);
        op.idempotency_key = op.operation_id;
        op.params["event_id"] = "";
        operations_->execute(op);
      }
    }
    return;
  }

  if (event.type == KeyPress) {
    char buffer[8] = {};
    XLookupString(const_cast<XKeyEvent*>(&event.xkey), buffer, sizeof(buffer),
                  nullptr, nullptr);
    const char key = buffer[0];
    if (key == 'r' || key == 'R') {
      if (operations_ == nullptr || !timeline_.initialized) {
        return;
      }
      loom::interaction::Operation op;
      op.type = "timeline_replay";
      op.origin = loom::interaction::OperationOrigin::Mouse;
      op.operation_id = "timeline-replay-" + std::to_string(++event_counter_);
      op.idempotency_key = op.operation_id;
      op.params["mode"] = "on";
      operations_->execute(op);
    } else if (key == 'h' || key == 'H') {
      if (operations_ == nullptr) {
        return;
      }
      loom::interaction::Operation op;
      op.type = "timeline_replay";
      op.origin = loom::interaction::OperationOrigin::Mouse;
      op.operation_id = "timeline-replay-" + std::to_string(++event_counter_);
      op.idempotency_key = op.operation_id;
      op.params["mode"] = "off";
      operations_->execute(op);
    } else if (key == '+' || key == '=') {
      if (operations_ == nullptr) {
        return;
      }
      loom::interaction::Operation op;
      op.type = "timeline_zoom";
      op.origin = loom::interaction::OperationOrigin::Mouse;
      op.operation_id = "timeline-zoom-" + std::to_string(++event_counter_);
      op.idempotency_key = op.operation_id;
      op.params["factor"] = "0.8";
      operations_->execute(op);
    } else if (key == '-' || key == '_') {
      if (operations_ == nullptr) {
        return;
      }
      loom::interaction::Operation op;
      op.type = "timeline_zoom";
      op.origin = loom::interaction::OperationOrigin::Mouse;
      op.operation_id = "timeline-zoom-" + std::to_string(++event_counter_);
      op.idempotency_key = op.operation_id;
      op.params["factor"] = "1.25";
      operations_->execute(op);
    } else if (key == 'n' || key == 'N') {
      if (operations_ == nullptr) {
        return;
      }
      loom::interaction::Operation op;
      op.type = "timeline";
      op.origin = loom::interaction::OperationOrigin::Mouse;
      op.operation_id = "timeline-now-" + std::to_string(++event_counter_);
      op.idempotency_key = op.operation_id;
      op.targets.push_back("now");
      operations_->execute(op);
    }
  }
}

void LoomDesktop::set_content_stores(loom::object::ObjectStore* objects,
                                     loom::task::TaskStore* tasks) {
  object_store_ = objects;
  task_store_ = tasks;
}

namespace {

// Unified command registry: every command name, description, usage,
// subcommand, parameter, completer and context help is defined exactly once
// here. Command registration, `help`, Tab completion and `?` all read from
// this single source, so they can never drift apart.
struct CommandParam {
  const char* name;
  const char* type;  // string|int|enum|object|task|app|box|path|region|color
  const char* description;
};

struct CommandSub {
  const char* name;
  const char* usage;
  const char* description;
};

struct CommandSpec {
  const char* name;
  const char* description;
  const char* usage;
  std::vector<CommandSub> subcommands;
  std::vector<CommandParam> params;
  // Completer kind used by Tab: none|app|object|task|box|path|region|style|
  // speed|central|dock|color|timeline|box_action|layout_region|history.
  const char* completer;
};

const std::vector<CommandSpec>& command_specs() {
  static const std::vector<CommandSpec> specs = {
      {"help", "展开/查询命令面板", "help [命令]",
       {{"app", "help app", "查看 app 命令的参数与示例"},
        {"box", "help box", "查看 box 命令的参数与示例"},
        {"timeline", "help timeline", "查看 timeline 命令的参数与示例"}},
       {{"命令", "string", "可选：要查看帮助的命令名"}}, "none"},
      {"reload", "重载对象、任务与时间轴", "reload", {}, {}, "none"},
      {"style", "切换桌面主题", "style dark|neon|paper",
       {{"dark", "style dark", "深色主题"},
        {"neon", "style neon", "霓虹主题"},
        {"paper", "style paper", "纸张主题"}},
       {{"主题", "enum", "dark|neon|paper"}}, "style"},
      {"speed", "调整三维动画速度", "speed off|slow|normal|fast",
       {{"off", "speed off", "关闭动画"},
        {"slow", "speed slow", "慢速"},
        {"normal", "speed normal", "正常"},
        {"fast", "speed fast", "快速"}},
       {{"速度", "enum", "off|slow|normal|fast"}}, "speed"},
      {"scan", "重设工作区并重新扫描", "scan [路径]",
       {}, {{"路径", "path", "可选：新的工作区根目录"}}, "path"},
      {"status", "显示主题、速度与扫描根", "status", {}, {}, "none"},
      {"objects", "搜索并选中匹配对象", "objects [关键字]",
       {}, {{"关键字", "string", "可选：对象路径/来源关键字"}}, "object"},
      {"select", "选择导航对象", "select <编号|next|prev|路径片段>",
       {{"next", "select next", "选择下一个"},
        {"prev", "select prev", "选择上一个"}},
       {{"对象", "object", "编号、next、prev 或路径片段"}}, "object"},
      {"tasks", "显示任务统计", "tasks", {}, {}, "none"},
      {"task", "显示任务详情", "task <任务ID>",
       {}, {{"任务ID", "task", "任务标识"}}, "task"},
      {"request", "提交任务请求，由 Brain 生成提案或澄清问题",
       "request <文本>", {}, {{"文本", "string", "自然语言请求"}}, "none"},
      {"questions", "查看待回答问题", "questions", {}, {}, "none"},
      {"answer", "回答 Brain 的澄清问题", "answer <问题ID> <文本>",
       {}, {{"问题ID", "string", "问题标识"},
            {"文本", "string", "回答内容"}}, "none"},
      {"approve", "授权 Draft/Ready 任务进入可执行状态", "approve <任务ID>",
       {}, {{"任务ID", "task", "任务标识"}}, "task"},
      {"run", "后台调度已授权任务并执行最小示例 Worker，可设超时",
       "run [timeout_ms]", {}, {{"timeout_ms", "int", "可选：超时毫秒"}}, "none"},
      {"cancel", "取消排队/运行中的任务（运行中发送协作取消信号）",
       "cancel <任务ID>", {}, {{"任务ID", "task", "任务标识"}}, "task"},
      {"events", "查看最近事件及关联 ID", "events [数量]",
       {}, {{"数量", "int", "可选：事件条数"}}, "none"},
      {"history", "按对象或任务查询时间轴历史", "history object|task <ID>",
       {{"object", "history object <ID>", "按对象查询"},
        {"task", "history task <ID>", "按任务查询"}},
       {{"类型", "enum", "object|task"}, {"ID", "string", "对象或任务标识"}},
       "history"},
      {"compare", "对比当前状态与最近历史事件", "compare object|task <ID>",
       {{"object", "compare object <ID>", "按对象对比"},
        {"task", "compare task <ID>", "按任务对比"}},
       {{"类型", "enum", "object|task"}, {"ID", "string", "对象或任务标识"}},
       "history"},
      {"timeline", "时间轴回放/缩放/平移/选择", "timeline replay|zoom|pan|select|now ...",
       {{"replay", "timeline replay [on|off]", "回放开关"},
        {"zoom", "timeline zoom in|out", "缩放"},
        {"pan", "timeline pan left|right [秒]", "平移"},
        {"select", "timeline select <activity_id>", "选择活动区间"},
        {"now", "timeline now", "定位到当前时间"}},
       {{"动作", "enum", "replay|zoom|pan|select|now"}}, "timeline"},
      {"move", "通过命令移动对象空间位置", "move <对象ID> <x> <y> <z>",
       {}, {{"对象ID", "object", "对象标识"},
            {"x", "string", "X 坐标"}, {"y", "string", "Y 坐标"},
            {"z", "string", "Z 坐标"}}, "object"},
      {"link", "建立对象空间关系", "link <对象ID> <对象ID> [关系]",
       {}, {{"对象ID", "object", "源对象"},
            {"对象ID", "object", "目标对象"},
            {"关系", "string", "可选：关系名"}}, "object"},
      {"app", "中央区嵌入应用（xterm/vim/emacs…），设置持久化；支持 app[<名称>] 括号属性",
       "app[<名称>] [参数...] | app[<名称>] env [KEY=VALUE...] | app[<名称>] args [参数...] | app close",
       {{"close", "app close", "关闭当前嵌入应用"},
        {"env", "app[emacs] env", "列出应用环境变量"},
        {"env-set", "app[emacs] env KEY=VALUE", "设置应用环境变量"},
        {"args", "app[vim] args -R", "配置/查看应用启动参数"},
        {"xterm", "app xterm", "嵌入 xterm"},
        {"vim", "app vim -v file.c", "嵌入 GUI vim 并传入参数"},
        {"emacs", "app emacs", "嵌入 emacs"}},
       {{"名称", "app", "应用名或 close"},
        {"参数", "string", "可选：一次性启动参数（如 -v file.c）"}}, "app"},
      {"close", "关闭当前嵌入应用（等价 app close，快捷键 F8）", "close",
       {}, {}, "none"},
      {"apps", "列出可嵌入的内置应用", "apps", {}, {}, "none"},
      {"boxes", "列出启动盒", "boxes", {}, {}, "none"},
      {"box", "建盒·设环境变量/启动命令/追加参数·按盒启动",
       "box <名称> create|env|cmd|arg|run|show|del",
       {{"create", "box <名称> create", "创建启动盒"},
        {"env", "box <名称> env KEY=VALUE", "设置环境变量"},
        {"cmd", "box <名称> cmd <程序> [参数...]", "设置启动命令"},
        {"arg", "box <名称> arg <参数...>", "追加启动参数"},
        {"run", "box <名称> run", "按盒启动"},
        {"show", "box <名称> show", "显示盒子配置"},
        {"del", "box <名称> del", "删除启动盒"}},
       {{"名称", "box", "盒子名"}, {"动作", "enum", "create|env|cmd|arg|run|show|del"}},
       "box_action"},
      {"layout", "调整各区域尺寸", "layout <区域> <像素>",
       {{"header", "layout header <像素>", "顶部状态区"},
        {"navigation", "layout navigation <像素>", "左侧导航区"},
        {"central", "layout central <像素>", "中央应用区"},
        {"context", "layout context <像素>", "右侧上下文区"},
        {"timeline", "layout timeline <像素>", "底部时间轴"}},
       {{"区域", "region", "header|navigation|central|context|timeline"},
        {"像素", "int", "区域尺寸"}}, "layout_region"},
      {"board", "按区域相对调整尺寸，0 重置", "board[<区域>] width <0|±像素[px]>",
       {{"left", "board[left] width -5[px]", "左侧导航区"},
        {"right", "board[right] width +10[px]", "右侧上下文区"},
        {"top", "board[top] height 0", "顶部状态区"},
        {"bottom", "board[bottom] height -20[px]", "底部时间轴"},
        {"center", "board[center] width -40[px]", "中央应用区"}},
       {{"区域", "region", "left|right|top|bottom|center"},
        {"动作", "enum", "width|wight|height|hight"},
        {"值", "string", "0=重置，±像素，可带[px]"}}, "layout_region"},
      {"central", "中央嵌入区占满或留半", "central full|half",
       {{"full", "central full", "占满"}, {"half", "central half", "留半"}},
       {{"模式", "enum", "full|half"}}, "central"},
      {"dock", "把嵌入窗口停靠到左/中/右区域", "dock left|center|right",
       {{"left", "dock left", "左侧"}, {"center", "dock center", "中间"},
        {"right", "dock right", "右侧"}},
       {{"位置", "enum", "left|center|right"}}, "dock"},
      {"manual", "打开 Markdown 手册（中央区域阅读，支持 HTML 生成）",
       "manual [章节|build|close]",
       {{"index", "manual", "章节列表"},
        {"build", "manual build [输出目录]", "生成 HTML 手册"},
        {"close", "manual close", "关闭手册"}},
       {{"章节", "string", "章节编号、ID 或标题片段"}}, "manual"},
      {"font", "设置界面字体大小", "font <8-40>",
       {}, {{"大小", "int", "8-40"}}, "none"},
      {"color", "设置颜色（bg/grid/node/warn/alert），color reset 恢复",
       "color <角色> <#rrggbb>",
       {{"bg", "color bg #rrggbb", "背景"}, {"grid", "color grid #rrggbb", "网格"},
        {"node", "color node #rrggbb", "节点"}, {"warn", "color warn #rrggbb", "警告"},
        {"alert", "color alert #rrggbb", "告警"}, {"reset", "color reset", "恢复默认"}},
       {{"角色", "color", "bg|grid|node|warn|alert|reset"},
        {"颜色", "string", "#rrggbb"}}, "color"},
  };
  return specs;
}

const CommandSpec* find_command_spec(const std::string& name) {
  for (const CommandSpec& spec : command_specs()) {
    if (name == spec.name) {
      return &spec;
    }
  }
  return nullptr;
}

std::string help_text(const std::string& topic) {
  const std::string needle = lowered(trimmed(topic));
  std::string text = "Loom DE 命令面板 · 输入命令后 Enter 执行 · Tab 补全 · ? 帮助\n";
  if (needle.empty()) {
    for (const CommandSpec& spec : command_specs()) {
      text += spec.usage;
      text += "  —  ";
      text += spec.description;
      text += '\n';
    }
    return text;
  }
  // `app launch ?` style: first token is the command, second the subcommand.
  std::istringstream parts(needle);
  std::string verb;
  parts >> verb;
  std::string sub;
  parts >> sub;
  const CommandSpec* spec = find_command_spec(verb);
  if (spec == nullptr) {
    return "没有这个命令: " + topic + "\n输入 help 查看全部命令";
  }
  text = "命令 " + std::string(spec->name) + " — " + spec->description + "\n";
  text += "用法: " + std::string(spec->usage) + "\n";
  if (!spec->params.empty()) {
    text += "参数:\n";
    for (const CommandParam& param : spec->params) {
      text += "  " + std::string(param.name) + " (" + param.type + "): " +
              param.description + "\n";
    }
  }
  if (!spec->subcommands.empty()) {
    text += "子命令:\n";
    for (const CommandSub& item : spec->subcommands) {
      text += "  " + std::string(item.usage) + "  —  " + item.description + "\n";
    }
  }
  if (!sub.empty()) {
    for (const CommandSub& item : spec->subcommands) {
      if (sub == item.name) {
        text += "示例: " + std::string(item.usage) + "\n";
        break;
      }
    }
  }
  return text;
}

}

void LoomDesktop::set_task_services(loom::brain::Brain* brain,
                                    loom::schedule::Scheduler* scheduler,
                                    loom::interaction::OperationEngine* operations,
                                    loom::platform::QuestionStore* questions) {
  if (application_registry_ == nullptr) {
    set_application_registry(nullptr);
  }
  brain_ = brain;
  scheduler_ = scheduler;
  operations_ = operations;
  question_store_ = questions;
  if (operations_ == nullptr) {
    return;
  }

  operations_->set_permission_checker([](const loom::interaction::Operation& op) {
    return op.permission_scope == loom::interaction::PermissionScope::ReadOnly ||
           op.permission_scope ==
               loom::interaction::PermissionScope::LocalReversible;
  });
  operations_->set_event_sink(
      [this](const loom::interaction::Operation& op,
             const loom::interaction::OperationResult& result) {
        record_event("operation." + result.status,
                     "type=" + op.type + " id=" + op.operation_id +
                         " origin=" + loom::interaction::to_string(op.origin) +
                         " error=" + result.error);
      });

  auto say = [this](const std::string& text) {
    header_message_ = text;
    header_message_until_ = std::chrono::steady_clock::now() +
                            std::chrono::seconds(6);
    update_header_hud();
    refresh_central_panel();
  };

  auto register_command = [this](const char* type) {
    loom::interaction::OperationHandler handler;
    handler.operation_type = type;
    handler.action = [this](const loom::interaction::Operation& op) {
      const auto raw = op.params.find("raw");
      if (raw != op.params.end()) {
        run_desktop_command(raw->second);
      }
      return loom::interaction::OperationResult::accepted(op, "desktop command");
    };
    operations_->register_operation(handler);
  };
  // Register exactly the commands declared in the unified registry (plus the
  // legacy aliases that existing profiles/tests rely on).
  for (const CommandSpec& spec : command_specs()) {
    register_command(spec.name);
  }
  for (const char* alias : {"theme", "search", "quit", "desktop_command"}) {
    register_command(alias);
  }

  loom::interaction::OperationHandler select_object_handler;
  select_object_handler.operation_type = "select_object";
  select_object_handler.action = [this](const loom::interaction::Operation& op) {
    const auto it = op.params.find("object_id");
    if (it != op.params.end() && !it->second.empty()) {
      selected_object_id_ = it->second;
      refresh_navigation_panel();
      refresh_context_panel();
      refresh_central_panel();
    }
    return loom::interaction::OperationResult::accepted(op, "object selected");
  };
  // F1 enters the command interface; this is a UI state change routed
  // through the same OperationEngine as every other shortcut.
  loom::interaction::OperationHandler command_mode_handler;
  command_mode_handler.operation_type = "command_mode";
  command_mode_handler.action = [this](const loom::interaction::Operation& op) {
    enter_command_mode();
    return loom::interaction::OperationResult::accepted(op, "command mode");
  };
  operations_->register_operation(command_mode_handler);

  // F8 closes the embedded application. This is the generic force path for
  // any embedded client (vim/emacs/xterm) that cannot be exited through its
  // own UI.
  loom::interaction::OperationHandler close_app_handler;
  close_app_handler.operation_type = "close_app";
  close_app_handler.action = [this](const loom::interaction::Operation& op) {
    close_embedded_applications();
    save_profile();
    record_event("desktop.app", "close");
    return loom::interaction::OperationResult::accepted(op, "app closed");
  };
  operations_->register_operation(close_app_handler);

  operations_->register_operation(select_object_handler);

  auto do_move = [this, say](const loom::interaction::Operation& op,
                        const std::string& object_id, double x, double y,
                        double z) -> loom::interaction::OperationResult {
    if (object_store_ == nullptr || object_id.empty()) {
      return loom::interaction::OperationResult::denied("missing object_id");
    }
    if (!object_store_->set_spatial_transform(object_id, x, y, z, 0.0, 0.0,
                                              0.0, 1.0, 1.0, 1.0)) {
      return loom::interaction::OperationResult::denied("object not found");
    }
    record_event("object.moved",
                 "object_id=" + object_id + " x=" + std::to_string(x) +
                     " y=" + std::to_string(y) + " z=" + std::to_string(z),
                 loom::platform::Severity::Info, op.operation_id, "");
    reload_content();
    say("对象已移动: " + object_id);
    return loom::interaction::OperationResult::accepted(op, "object moved");
  };

  loom::interaction::OperationHandler move_handler;
  move_handler.operation_type = "move_object";
  move_handler.action = [this, do_move](
                            const loom::interaction::Operation& op) {
    const auto id = op.params.find("object_id");
    const auto x = op.params.find("x");
    const auto y = op.params.find("y");
    const auto z = op.params.find("z");
    if (id == op.params.end() || x == op.params.end() ||
        y == op.params.end() || z == op.params.end()) {
      return loom::interaction::OperationResult::denied("missing move params");
    }
    return do_move(op, id->second, std::atof(x->second.c_str()),
                   std::atof(y->second.c_str()), std::atof(z->second.c_str()));
  };
  operations_->register_operation(move_handler);

  loom::interaction::OperationHandler move_command_handler;
  move_command_handler.operation_type = "move";
  move_command_handler.action = [this, do_move](
                                    const loom::interaction::Operation& op) {
    if (op.targets.size() < 4) {
      return loom::interaction::OperationResult::denied(
          "用法: move <对象ID> <x> <y> <z>");
    }
    return do_move(op, op.targets[0], std::atof(op.targets[1].c_str()),
                   std::atof(op.targets[2].c_str()),
                   std::atof(op.targets[3].c_str()));
  };
  operations_->register_operation(move_command_handler);

  auto do_link = [this, say](const loom::interaction::Operation& op,
                        const std::string& from, const std::string& to,
                        const std::string& kind)
      -> loom::interaction::OperationResult {
    if (object_store_ == nullptr || from.empty() || to.empty()) {
      return loom::interaction::OperationResult::denied("missing relation ends");
    }
    if (!object_store_->add_relation(from, to, kind, "desktop")) {
      return loom::interaction::OperationResult::denied("relation failed");
    }
    record_event("object.linked",
                 "from=" + from + " to=" + to + " relation=" + kind,
                 loom::platform::Severity::Info, op.operation_id, "");
    reload_content();
    say("关系已建立: " + from + " -> " + to);
    return loom::interaction::OperationResult::accepted(op, "relation linked");
  };

  loom::interaction::OperationHandler link_handler;
  link_handler.operation_type = "link_objects";
  link_handler.action = [this, do_link](
                            const loom::interaction::Operation& op) {
    const auto from = op.params.find("from");
    const auto to = op.params.find("to");
    if (from == op.params.end() || to == op.params.end()) {
      return loom::interaction::OperationResult::denied("missing relation ends");
    }
    const auto relation = op.params.find("relation");
    const std::string kind = relation == op.params.end() ? "spatial"
                                                         : relation->second;
    return do_link(op, from->second, to->second, kind);
  };
  operations_->register_operation(link_handler);

  loom::interaction::OperationHandler link_command_handler;
  link_command_handler.operation_type = "link";
  link_command_handler.action = [this, do_link](
                                    const loom::interaction::Operation& op) {
    if (op.targets.size() < 2) {
      return loom::interaction::OperationResult::denied(
          "用法: link <对象ID> <对象ID> [关系]");
    }
    const std::string kind =
        op.targets.size() > 2 ? op.targets[2] : "spatial";
    return do_link(op, op.targets[0], op.targets[1], kind);
  };
  operations_->register_operation(link_command_handler);

  loom::interaction::OperationHandler camera_orbit_handler;
  camera_orbit_handler.operation_type = "camera_orbit";
  camera_orbit_handler.action = [this](const loom::interaction::Operation& op) {
    const int index = std::atoi(op.params.at("panel").c_str());
    if (index < 0 || index >= static_cast<int>(spatial_panels_.size())) {
      return loom::interaction::OperationResult::denied("invalid panel");
    }
    SpatialPanelState& panel = spatial_panels_[index];
    panel.camera_theta_x += std::atof(op.params.at("dy").c_str()) * 0.01;
    panel.camera_theta_y += std::atof(op.params.at("dx").c_str()) * 0.01;
    panel.camera.orbit(panel.camera_theta_x, panel.camera_theta_y);
    panel.camera_user_controlled = true;
    return loom::interaction::OperationResult::accepted(op, "camera orbit");
  };
  operations_->register_operation(camera_orbit_handler);

  loom::interaction::OperationHandler camera_pan_handler;
  camera_pan_handler.operation_type = "camera_pan";
  camera_pan_handler.action = [this](const loom::interaction::Operation& op) {
    const int index = std::atoi(op.params.at("panel").c_str());
    if (index < 0 || index >= static_cast<int>(spatial_panels_.size())) {
      return loom::interaction::OperationResult::denied("invalid panel");
    }
    SpatialPanelState& panel = spatial_panels_[index];
    panel.camera.pan(std::atof(op.params.at("dx").c_str()) * 0.01,
                     std::atof(op.params.at("dy").c_str()) * 0.01);
    panel.camera_user_controlled = true;
    return loom::interaction::OperationResult::accepted(op, "camera pan");
  };
  operations_->register_operation(camera_pan_handler);

  loom::interaction::OperationHandler camera_zoom_handler;
  camera_zoom_handler.operation_type = "camera_zoom";
  camera_zoom_handler.action = [this](const loom::interaction::Operation& op) {
    const int index = std::atoi(op.params.at("panel").c_str());
    if (index < 0 || index >= static_cast<int>(spatial_panels_.size())) {
      return loom::interaction::OperationResult::denied("invalid panel");
    }
    SpatialPanelState& panel = spatial_panels_[index];
    const auto factor = op.params.find("factor");
    panel.camera.zoom(std::atof(factor == op.params.end() ? "1.0"
                                                         : factor->second.c_str()));
    panel.camera_user_controlled = true;
    return loom::interaction::OperationResult::accepted(op, "camera zoom");
  };
  operations_->register_operation(camera_zoom_handler);

  loom::interaction::OperationHandler zoom_handler;
  zoom_handler.operation_type = "timeline_zoom";
  zoom_handler.action = [this](const loom::interaction::Operation& op) {
    double factor = 0.8;
    const auto it = op.params.find("factor");
    if (it != op.params.end()) {
      factor = std::atof(it->second.c_str());
    }
    timeline_.window_ms = std::max<int64_t>(
        kTimelineMinWindowMs,
        std::min<int64_t>(
            kTimelineMaxWindowMs,
            static_cast<int64_t>(timeline_.window_ms * factor)));
    refresh_timeline_panel(true);
    return loom::interaction::OperationResult::accepted(op, "timeline zoom");
  };
  operations_->register_operation(zoom_handler);

  loom::interaction::OperationHandler select_handler;
  select_handler.operation_type = "timeline_select";
  select_handler.action = [this](const loom::interaction::Operation& op) {
    const auto it = op.params.find("event_id");
    if (it != op.params.end()) {
      timeline_.selected_event_id = it->second;
    }
    update_timeline_hud();
    return loom::interaction::OperationResult::accepted(op, "timeline select");
  };
  operations_->register_operation(select_handler);

  loom::interaction::OperationHandler interval_select_handler;
  interval_select_handler.operation_type = "timeline_select_interval";
  interval_select_handler.action = [this](
                                       const loom::interaction::Operation& op) {
    const auto it = op.params.find("interval_id");
    if (it != op.params.end()) {
      timeline_.selected_interval_id = it->second;
      timeline_.selected_event_id.clear();
    }
    update_timeline_hud();
    return loom::interaction::OperationResult::accepted(
        op, "timeline interval select");
  };
  operations_->register_operation(interval_select_handler);

  loom::interaction::OperationHandler replay_handler;
  replay_handler.operation_type = "timeline_replay";
  replay_handler.action = [this](const loom::interaction::Operation& op) {
    if (!timeline_.initialized) {
      return loom::interaction::OperationResult::accepted(op, "not initialized");
    }
    const auto mode = op.params.find("mode");
    if (mode != op.params.end() && mode->second == "on") {
      timeline_.replay = true;
    } else if (mode != op.params.end() && mode->second == "off") {
      timeline_.replay = false;
    } else {
      timeline_.replay = !timeline_.replay;
    }
    if (timeline_.replay) {
      timeline_.replay_cursor_ms = static_cast<double>(
          timeline_.center_ms - timeline_.window_ms / 2);
    }
    refresh_timeline_panel(true);
    return loom::interaction::OperationResult::accepted(op, "timeline replay");
  };
  operations_->register_operation(replay_handler);

  loom::interaction::OperationHandler compare_handler;
  compare_handler.operation_type = "compare";
  compare_handler.action = [this, say](
                               const loom::interaction::Operation& op) {
    std::istringstream input(
        op.params.count("raw") ? op.params.at("raw") : std::string());
    std::string verb;
    std::string kind;
    input >> verb >> kind;
    std::string id;
    std::getline(input, id);
    id = trimmed(id);
    std::string type = lowered(kind);
    if (type != "object" && type != "task") {
      if (!id.empty()) {
        id = kind + " " + id;
      } else {
        id = kind;
      }
      type.clear();
    }
    if (id.empty()) {
      return loom::interaction::OperationResult::denied(
          "用法: compare object|task <ID>");
    }
    auto find_object = [this](const std::string& query,
                              loom::object::Object& out) {
      if (object_store_ == nullptr) {
        return false;
      }
      if (object_store_->get(query, out)) {
        return true;
      }
      const auto ids = object_store_->search(query);
      return !ids.empty() && object_store_->get(ids.front(), out);
    };
    auto find_task = [this](const std::string& query) -> const loom::task::Task* {
      if (task_store_ == nullptr) {
        return nullptr;
      }
      tasks_ = task_store_->load_all();
      for (const auto& task : tasks_) {
        if (task.task_id == query || task.identity == query) {
          return &task;
        }
      }
      return nullptr;
    };
    if (type.empty() || type == "object") {
      loom::object::Object object;
      if (find_object(id, object)) {
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        double rx = 0.0;
        double ry = 0.0;
        double rz = 0.0;
        double sx = 1.0;
        double sy = 1.0;
        double sz = 1.0;
        const bool has_transform = object_store_->get_spatial_transform(
            object.object_id, x, y, z, rx, ry, rz, sx, sy, sz);
        std::vector<loom::platform::EventEnvelope> events;
        if (event_store_ != nullptr) {
          event_store_->load_events_matching(object.object_id, events);
        }
        const loom::platform::EventEnvelope* last_move = nullptr;
        for (const auto& event : events) {
          if (event.event_type == "object.moved") {
            last_move = &event;
          }
        }
        std::string text = "对象 " + object.object_id + " · 当前 ";
        if (has_transform) {
          text += "x=" + std::to_string(x) + " y=" + std::to_string(y) +
                  " z=" + std::to_string(z);
        } else {
          text += "无空间位置";
        }
        if (last_move != nullptr) {
          text += " · 历史 x=" + payload_field(last_move->payload, "x") +
                  " y=" + payload_field(last_move->payload, "y") +
                  " z=" + payload_field(last_move->payload, "z") + " · " +
                  format_clock_ms(last_move->occurred_at_ms, true);
        } else {
          text += " · 无移动历史";
        }
        say(text);
        return loom::interaction::OperationResult::accepted(op, text);
      }
      if (!type.empty()) {
        return loom::interaction::OperationResult::denied("对象不存在: " + id);
      }
    }
    if (type.empty() || type == "task") {
      const loom::task::Task* task = find_task(id);
      if (task != nullptr) {
        std::vector<loom::platform::EventEnvelope> events;
        if (event_store_ != nullptr) {
          event_store_->load_events_matching(task->task_id, events);
        }
        const loom::platform::EventEnvelope* last_transition = nullptr;
        for (const auto& event : events) {
          if (event.event_type == "task.transition") {
            last_transition = &event;
          }
        }
        std::string text = "任务 " + task->task_id + " · 当前 " +
                           loom::task::to_string(task->state);
        if (last_transition != nullptr) {
          text += " · 历史 " + last_transition->payload + " · " +
                  format_clock_ms(last_transition->occurred_at_ms, true);
        } else {
          text += " · 无状态历史";
        }
        say(text);
        return loom::interaction::OperationResult::accepted(op, text);
      }
      if (type == "task") {
        return loom::interaction::OperationResult::denied("任务不存在: " + id);
      }
    }
    return loom::interaction::OperationResult::denied("未找到对象或任务: " + id);
  };
  operations_->register_operation(compare_handler);

  loom::interaction::OperationHandler timeline_command_handler;
  timeline_command_handler.operation_type = "timeline";
  timeline_command_handler.action = [this, say](
                                        const loom::interaction::Operation& op) {
    if (!timeline_.initialized) {
      // Command-driven use (tests, headless control) must still be able to
      // pan/zoom/locate the timeline before the first surface refresh.
      const int64_t now_ms =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count();
      timeline_.initialized = true;
      timeline_.center_ms = now_ms;
      timeline_.replay_cursor_ms = static_cast<double>(now_ms);
    }
    const std::string action =
        op.targets.size() > 0 ? lowered(op.targets[0]) : std::string();
    const std::string value =
        op.targets.size() > 1 ? lowered(op.targets[1]) : std::string();
    if (action == "replay") {
      if (value == "on") {
        timeline_.replay = true;
      } else if (value == "off") {
        timeline_.replay = false;
      } else {
        timeline_.replay = !timeline_.replay;
      }
      if (timeline_.replay) {
        timeline_.replay_cursor_ms = static_cast<double>(
            timeline_.center_ms - timeline_.window_ms / 2);
      }
      refresh_timeline_panel(true);
      say(timeline_.replay ? "时间轴回放已开启" : "时间轴回放已关闭");
      return loom::interaction::OperationResult::accepted(
          op, timeline_.replay ? "回放已开启" : "回放已关闭");
    }
    if (action == "zoom") {
      double factor = 1.0;
      if (value == "in") {
        factor = 0.8;
      } else if (value == "out") {
        factor = 1.25;
      } else if (!value.empty()) {
        factor = std::atof(value.c_str());
      }
      timeline_.window_ms = std::max<int64_t>(
          kTimelineMinWindowMs,
          std::min<int64_t>(
              kTimelineMaxWindowMs,
              static_cast<int64_t>(timeline_.window_ms * factor)));
      refresh_timeline_panel(true);
      say("时间轴已缩放");
      return loom::interaction::OperationResult::accepted(op, "时间轴已缩放");
    }
    if (action == "pan") {
      const double seconds =
          op.targets.size() > 2 ? std::atof(op.targets[2].c_str()) : 60.0;
      int64_t delta = static_cast<int64_t>(seconds * 1000.0);
      if (value == "left") {
        delta = -delta;
      }
      timeline_.center_ms += delta;
      if (timeline_.replay) {
        timeline_.replay_cursor_ms += static_cast<double>(delta);
      }
      refresh_timeline_panel(true);
      say("时间轴已平移");
      return loom::interaction::OperationResult::accepted(op, "时间轴已平移");
    }
    if (action == "select") {
      timeline_.selected_interval_id = value;
      timeline_.selected_event_id.clear();
      update_timeline_hud();
      refresh_timeline_panel(true);
      say(value.empty() ? "已取消选择" : "已选择活动区间: " + value);
      return loom::interaction::OperationResult::accepted(op, "已选择活动区间");
    }
    if (action == "now") {
      const int64_t now_ms =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count();
      timeline_.replay = false;
      timeline_.center_ms = now_ms;
      timeline_.replay_cursor_ms = static_cast<double>(now_ms);
      refresh_timeline_panel(true);
      say("时间轴已定位到当前时间");
      return loom::interaction::OperationResult::accepted(op, "已定位当前时间");
    }
    return loom::interaction::OperationResult::denied(
        "用法: timeline replay|zoom|pan|select|now ...");
  };
  operations_->register_operation(timeline_command_handler);

  if (scheduler_ != nullptr) {
    auto& workers = scheduler_->registry();
    workers.register_worker(
        "object_lookup",
        [this](const loom::schedule::ExecutionRequest&,
               const loom::task::Task& task) {
          return std::make_unique<ObjectLookupWorker>(object_store_, task_store_,
                                                      task);
        },
        {"object_lookup", "object_lookup", "1.0",
         "query, locate and inspect objects and tasks",
         {"query", "locate", "inspect"}});
    workers.register_worker(
        "application_action",
        [this](const loom::schedule::ExecutionRequest& request,
               const loom::task::Task&) {
          return loom::schedule::make_application_worker(
              request, [this](const std::string& action,
                              const std::string& application_id,
                              const std::vector<std::string>& args,
                              const std::vector<std::pair<std::string, std::string>>& env) {
                std::map<std::string, std::string> params;
                if (!args.empty()) {
                  std::string joined;
                  for (const auto& arg : args) {
                    if (!joined.empty()) joined += " ";
                    joined += arg;
                  }
                  params["args"] = joined;
                }
                for (const auto& [key, value] : env) {
                  params["env." + key] = value;
                }
                std::string error;
                const bool ok =
                    application_registry_ != nullptr &&
                    application_registry_->perform(application_id, action,
                                                   params, &error);
                return loom::schedule::WorkerResult{
                    ok, ok ? "application action completed" : "", error, !ok};
              });
        },
        {"application_action", "application_action", "1.0",
         "launch, close and inspect registered applications",
         {"launch", "close", "status"}});
    workers.register_worker(
        "command_execution",
        [](const loom::schedule::ExecutionRequest& request,
           const loom::task::Task&) {
          return loom::schedule::make_command_worker(request);
        },
        {"command_execution", "command_execution", "1.0",
         "execute allow-listed system inspection commands",
         {"execute", "inspect_result"}});
    workers.register_worker(
        "document_operation",
        [](const loom::schedule::ExecutionRequest& request,
           const loom::task::Task&) {
          return loom::schedule::make_document_worker(request);
        },
        {"document_operation", "document_operation", "1.0",
         "open and read native documents",
         {"open", "read"}});
    scheduler_->set_worker_factory(
        [this](const loom::schedule::ExecutionRequest&,
               const loom::task::Task& task) {
          return std::make_unique<ObjectLookupWorker>(object_store_, task_store_,
                                                      task);
        });
  }
}

void LoomDesktop::set_application_registry(
    loom::integration::ApplicationRegistry* registry) {
  application_registry_ = registry;
  if (application_registry_ == nullptr) {
    if (!owned_application_registry_) {
      owned_application_registry_ =
          std::make_unique<loom::integration::ApplicationRegistry>();
    }
    application_registry_ = owned_application_registry_.get();
  }
  application_registry_->set_event_store(event_store_);

  auto register_app = [this](const std::string& id, const std::string& name,
                             const std::string& executable,
                             const std::vector<std::string>& actions) {
    if (application_registry_->has_application(id)) {
      return;
    }
    auto adapter = std::make_unique<loom::integration::X11ApplicationAdapter>(
        id,
        loom::integration::ApplicationCapability{id, "1.0", actions},
        [this, id](const loom::integration::ApplicationLaunchSpec& spec,
                   std::string* error) {
          std::vector<std::pair<std::string, std::string>> env(spec.env.begin(),
                                                               spec.env.end());
          return perform_application_action("launch", id, spec.args, env,
                                            8000, error);
        },
        [this, id](int timeout_ms, std::string* error) {
          (void)timeout_ms;
          return perform_application_action("close", id, {}, {}, 8000, error);
        },
        [this](const std::string& action,
               const std::map<std::string, std::string>&,
               std::string* error) {
          if (action == "status") {
            return true;
          }
          if (error) *error = "unsupported application action: " + action;
          return false;
        },
        [this, id]() {
          for (const auto& run : app_runs_) {
            if (run.label == id && run.end_ms == 0) {
              return loom::integration::ApplicationState::Running;
            }
          }
          return loom::integration::ApplicationState::Stopped;
        },
        [this, id]() {
          for (const auto& run : app_runs_) {
            if (run.label == id && run.end_ms == 0) {
              return run.pid;
            }
          }
          return static_cast<pid_t>(0);
        },
        [this, id]() {
          for (const auto& run : app_runs_) {
            if (run.label == id && run.end_ms == 0) {
              return run.window_id;
            }
          }
          return static_cast<uint64_t>(0);
        });
    application_registry_->register_application(id, name, executable,
                                                std::move(adapter));
  };
  register_app("xterm", "XTerm", "xterm", {"launch", "close", "status"});
  register_app("terminal", "Terminal", "xterm", {"launch", "close", "status"});
  register_app("vim", "Vim", "gvim", {"launch", "close", "status"});
  register_app("nano", "Nano", "xterm", {"launch", "close", "status"});
  register_app("emacs", "Emacs", "emacs", {"launch", "close", "status"});
  register_app("htop", "htop", "xterm", {"launch", "close", "status"});
  register_app("top", "top", "xterm", {"launch", "close", "status"});
  register_app("bash", "Bash", "xterm", {"launch", "close", "status"});
  register_app("sh", "Sh", "xterm", {"launch", "close", "status"});
  register_app("firefox", "Firefox", "firefox", {"launch", "close", "status"});
  register_app("gimp", "GIMP", "gimp", {"launch", "close", "status"});
}

bool LoomDesktop::perform_application_action(
    const std::string& action, const std::string& application_id,
    const std::vector<std::string>& args,
    const std::vector<std::pair<std::string, std::string>>& env,
    int timeout_ms, std::string* error) {
  auto execute = [&]() -> std::pair<bool, std::string> {
    if (action == "launch" || action == "start") {
      embed_application(application_id, args, &env);
      bool ok = false;
      for (const auto& run : app_runs_) {
        if (run.label == application_id && run.end_ms == 0) {
          ok = true;
          break;
        }
      }
      return {ok, ok ? "" : "application window was not embedded"};
    }
    if (action == "close" || action == "stop") {
      const bool ok = close_embedded_application(application_id);
      return {ok, ok ? "" : "application is not embedded"};
    }
    return {false, "unsupported application action: " + action};
  };

  if (std::this_thread::get_id() == ui_thread_id_) {
    const auto result = execute();
    if (error) *error = result.second;
    return result.first;
  }

  auto pending = std::make_shared<PendingAppAction>();
  pending->action = action;
  pending->application_id = application_id;
  pending->args = args;
  pending->env = env;
  auto future = pending->promise.get_future();
  {
    std::lock_guard<std::mutex> lock(app_action_mutex_);
    pending_app_actions_.push_back(pending);
  }
  if (future.wait_for(std::chrono::milliseconds(timeout_ms)) !=
      std::future_status::ready) {
    if (error) *error = "application action timeout";
    return false;
  }
  const auto result = future.get();
  if (error) *error = result.second;
  return result.first;
}

void LoomDesktop::process_pending_application_actions() {
  std::deque<std::shared_ptr<PendingAppAction>> pending;
  {
    std::lock_guard<std::mutex> lock(app_action_mutex_);
    pending.swap(pending_app_actions_);
  }
  for (auto& action : pending) {
    std::pair<bool, std::string> result;
    if (action->action == "launch" || action->action == "start") {
      embed_application(action->application_id, action->args, &action->env);
      bool ok = false;
      for (const auto& run : app_runs_) {
        if (run.label == action->application_id && run.end_ms == 0) {
          ok = true;
          break;
        }
      }
      result = {ok, ok ? "" : "application window was not embedded"};
    } else if (action->action == "close" || action->action == "stop") {
      const bool ok = close_embedded_application(action->application_id);
      result = {ok, ok ? "" : "application is not embedded"};
    } else {
      result = {false, "unsupported application action: " + action->action};
    }
    action->promise.set_value(result);
  }
}

void LoomDesktop::execute_command(const std::string& line) {
  exec_command(line);
}

std::vector<std::string> LoomDesktop::command_names() const {
  std::vector<std::string> names;
  for (const CommandSpec& spec : command_specs()) {
    names.push_back(spec.name);
  }
  return names;
}

std::vector<std::string> LoomDesktop::command_completions(
    const std::string& buffer) const {
  return completion_candidates_for(buffer);
}

std::string LoomDesktop::command_help_text(const std::string& topic) const {
  return help_text(topic);
}

void LoomDesktop::simulate_display_change(
    const std::vector<graphics::MonitorInfo>& outputs, bool primary_changed) {
  graphics::Monitors::ScanResult result;
  result.outputs = outputs;
  resize_main_for_display_change(result, primary_changed);
}

void LoomDesktop::exec_command(const std::string& line) {
  if (operations_ == nullptr) {
    run_desktop_command(line);
    return;
  }
  auto parsed = loom::interaction::CommandParser().parse(line);
  if (!parsed.ok) {
    header_message_ = "命令格式错误: " + parsed.error;
    header_message_until_ = std::chrono::steady_clock::now() +
                            std::chrono::seconds(6);
    update_header_hud();
    return;
  }
  loom::interaction::Operation operation = parsed.operation;
  operation.origin = loom::interaction::OperationOrigin::Command;
  operation.requested_by = "user";
  operation.operation_id =
      "command-" + std::to_string(++event_counter_) + "-" +
      std::to_string(std::hash<std::string>{}(line));
  operation.idempotency_key = operation.operation_id;
  operation.params["raw"] = line;
  const auto result = operations_->execute(operation);
  if (!result.success) {
    header_message_ = "操作被拒绝: " + result.error;
    header_message_until_ = std::chrono::steady_clock::now() +
                            std::chrono::seconds(6);
    update_header_hud();
  }
}

void LoomDesktop::set_workspace_root(const std::string& root) {
  workspace_root_ = root;
}

namespace {

std::string trimmed(const std::string& value) {
  const auto begin = value.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) {
    return std::string();
  }
  const auto end = value.find_last_not_of(" \t\r\n");
  return value.substr(begin, end - begin + 1);
}

std::string lowered(std::string value) {
  for (char& character : value) {
    character = static_cast<char>(
        std::tolower(static_cast<unsigned char>(character)));
  }
  return value;
}

std::string expand_home(const std::string& path) {
  if (path.rfind("~/", 0) == 0 || path == "~") {
    const char* home = std::getenv("HOME");
    if (home != nullptr && home[0] != '\0') {
      return std::string(home) + path.substr(1);
    }
  }
  return path;
}

std::string history_file_path(const std::string& profile_path) {
  std::string path = profile_path.empty() ? "~/.loom/profile.conf" : profile_path;
  path = expand_home(path);
  const std::size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) {
    return "command_history";
  }
  return path.substr(0, slash) + "/command_history";
}

std::string resolved_path(const std::string& path) {
  const std::string expanded = expand_home(trimmed(path));
  if (expanded.empty()) {
    return expanded;
  }
  if (expanded[0] == '/') {
    return expanded;
  }
  char cwd[4096];
  if (::getcwd(cwd, sizeof(cwd)) == nullptr) {
    return expanded;
  }
  return std::string(cwd) + "/" + expanded;
}

}  // namespace

void LoomDesktop::set_profile_path(const std::string& path) {
  profile_path_ = path;
  if (profile_path_.empty()) {
    return;
  }
  std::ifstream input(expand_home(profile_path_));
  if (input) {
    std::string line;
    while (std::getline(input, line)) {
      const std::size_t comment = line.find('#');
      if (comment != std::string::npos) {
        line.resize(comment);
      }
      const std::size_t separator = line.find('=');
      if (separator == std::string::npos) {
        continue;
      }
      const std::string key = lowered(trimmed(line.substr(0, separator)));
      const std::string value = trimmed(line.substr(separator + 1));
      if (key == "theme" || key == "style") {
        if (value == "neon") {
          theme_ = 1;
        } else if (value == "paper") {
          theme_ = 2;
        } else {
          theme_ = 0;
        }
      } else if (key == "speed") {
        if (value == "off") {
          camera_speed_scale_ = 0.0;
        } else if (value == "slow") {
          camera_speed_scale_ = 0.35;
        } else if (value == "fast") {
          camera_speed_scale_ = 2.5;
        } else {
          camera_speed_scale_ = 1.0;
        }
      } else if (key == "scan_root") {
        if (!value.empty()) {
          workspace_root_ = resolved_path(value);
        }
      } else if (key == "central_app") {
        central_app_ = value;
      } else if (key == "central_span") {
        central_span_ = value == "full" ? "full" : "half";
      } else if (key == "dock") {
        if (value == "left") {
          dock_host_ = kNavigationIndex;
        } else if (value == "right") {
          dock_host_ = kContextIndex;
        } else {
          dock_host_ = kCentralIndex;
        }
      } else if (key == "font") {
        if (!value.empty()) {
          font_size_ = std::min(40, std::max(8, std::atoi(value.c_str())));
        }
      } else if (key.rfind("color.", 0) == 0) {
        const int role = color_role_index(key.substr(6));
        float color[3] = {};
        if (role >= 0 && parse_hex_color(value, color)) {
          override_active_[role] = true;
          for (int channel = 0; channel < 3; ++channel) {
            override_colors_[role][channel] = color[channel];
          }
        }
      } else if (key.rfind("app_args.", 0) == 0) {
        const std::string app_name = lowered(key.substr(9));
        if (!app_name.empty()) {
          app_args_[app_name].push_back(value);
        }
      } else if (key.rfind("app_env.", 0) == 0) {
        const std::string app_name = lowered(key.substr(8));
        const std::size_t equals = value.find('=');
        if (!app_name.empty() && equals != std::string::npos) {
          app_envs_[app_name].emplace_back(
              trimmed(value.substr(0, equals)),
              trimmed(value.substr(equals + 1)));
        }
      } else if (key.rfind("board.", 0) == 0) {
        const std::string region = lowered(key.substr(6));
        const int size = std::atoi(value.c_str());
        if (!region.empty() && size >= 0) {
          board_sizes_[region] = size;
        }
      } else if (key.rfind("box.", 0) == 0) {
        const std::string box_key = key.substr(4);
        const std::size_t dot = box_key.find_last_of('.');
        if (dot != std::string::npos && dot > 0) {
          const std::string name = box_key.substr(0, dot);
          const std::string field = lowered(box_key.substr(dot + 1));
          LaunchBox& box = ensure_box(name);
          if (field == "command") {
            box.command = value;
          } else if (field == "arg") {
            box.args.push_back(value);
          } else if (field == "env") {
            const std::size_t equals = value.find('=');
            if (equals != std::string::npos) {
              const std::string env_key = trimmed(value.substr(0, equals));
              const std::string env_value = trimmed(value.substr(equals + 1));
              bool replaced = false;
              for (auto& env : box.envs) {
                if (env.first == env_key) {
                  env.second = env_value;
                  replaced = true;
                  break;
                }
              }
              if (!replaced) {
                box.envs.emplace_back(env_key, env_value);
              }
            }
          }
        }
      }
    }
  }
  // Restore persisted command history (one command per line).
  {
    std::ifstream history(history_file_path(profile_path_));
    std::string entry;
    while (std::getline(history, entry)) {
      if (!entry.empty()) {
        command_history_.push_back(entry);
      }
    }
    if (command_history_.size() > 200) {
      command_history_.erase(
          command_history_.begin(),
          command_history_.begin() +
              static_cast<std::ptrdiff_t>(command_history_.size() - 200));
    }
  }
  apply_font_size();
  apply_theme(theme_);
  apply_color_overrides();
  set_camera_speed_scale(camera_speed_scale_);
}

void LoomDesktop::set_theme(int theme) {
  apply_theme(theme);
}

void LoomDesktop::set_camera_speed_scale(double scale) {
  camera_speed_scale_ = std::max(0.0, scale);
  for (int index = 0; index < kSpatialPanelCount; ++index) {
    kPanelCameras[index].speed =
        kPanelBaseSpeed[index] * camera_speed_scale_;
  }
}

void LoomDesktop::apply_theme(int theme) {
  theme_ = std::min(2, std::max(0, theme));
  for (auto& panel : spatial_panels_) {
    if (panel.renderer != nullptr) {
      panel.renderer->set_theme(theme_);
    }
  }
}

LoomDesktop::LaunchBox* LoomDesktop::find_box(const std::string& name) {
  for (LaunchBox& box : boxes_) {
    if (box.name == name) {
      return &box;
    }
  }
  return nullptr;
}

LoomDesktop::LaunchBox& LoomDesktop::ensure_box(const std::string& name) {
  if (LaunchBox* found = find_box(name)) {
    return *found;
  }
  LaunchBox box;
  box.name = name;
  boxes_.push_back(std::move(box));
  return boxes_.back();
}

std::string LoomDesktop::record_event(const std::string& type,
                                      const std::string& payload,
                                      loom::platform::Severity severity,
                                      const std::string& correlation_id,
                                      const std::string& causation_id) {
  if (event_store_ == nullptr) {
    return std::string();
  }
  const auto now_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count();
  loom::platform::EventEnvelope event;
  event.event_id = "loom-desktop-" + std::to_string(now_ms) + "-" +
                   std::to_string(++event_counter_);
  event.event_type = type;
  event.schema_version = 1;
  event.occurred_at_ms = now_ms;
  event.observed_at_ms = now_ms;
  event.source_id = "loom-desktop";
  event.correlation_id = correlation_id;
  event.causation_id = causation_id;
  event.payload = payload;
  event.severity = severity;
  if (event_store_->add_event(event)) {
    refresh_timeline_panel(true);
  }
  return event.event_id;
}

void LoomDesktop::apply_color_overrides() {
  for (auto& panel : spatial_panels_) {
    if (panel.renderer == nullptr) {
      continue;
    }
    panel.renderer->clear_color_overrides();
    for (int role = 0; role < 5; ++role) {
      if (!override_active_[role]) {
        continue;
      }
      panel.renderer->set_color_override(role, override_colors_[role][0],
                                         override_colors_[role][1],
                                         override_colors_[role][2]);
    }
  }
}

void LoomDesktop::apply_font_size() {
  font_size_ = std::min(40, std::max(8, font_size_));
  hud_text_font_size_ = font_size_;
  refresh_navigation_panel();
  refresh_context_panel();
  refresh_central_panel();
  refresh_timeline_panel(true);
  update_header_hud();
}

void LoomDesktop::save_profile() {
  std::string path = profile_path_;
  if (path.empty()) {
    path = "~/.loom/profile.conf";
  }
  path = expand_home(path);
  const std::size_t slash = path.find_last_of('/');
  if (slash != std::string::npos && slash > 0) {
    std::error_code ec;
    std::filesystem::create_directories(path.substr(0, slash), ec);
  }
  std::ofstream output(path);
  if (!output) {
    if (logger_) {
      logger_->warn("profile save failed: " + path);
    }
    return;
  }
  const char* theme_name = theme_ == 1 ? "neon" : theme_ == 2 ? "paper"
                                                             : "dark";
  const char* speed_name = "normal";
  if (camera_speed_scale_ <= 0.01) {
    speed_name = "off";
  } else if (camera_speed_scale_ < 0.7) {
    speed_name = "slow";
  } else if (camera_speed_scale_ > 1.8) {
    speed_name = "fast";
  }
  output << "# Loom desktop profile\n";
  output << "theme=" << theme_name << "\n";
  output << "speed=" << speed_name << "\n";
  output << "scan_root=" << workspace_root_ << "\n";
  output << "central_app=" << central_app_ << "\n";
  output << "central_span=" << central_span_ << "\n";
  const char* dock_name = dock_host_ == kNavigationIndex
                              ? "left"
                              : dock_host_ == kContextIndex ? "right" : "center";
  output << "dock=" << dock_name << "\n";
  output << "font=" << font_size_ << "\n";
  const char* role_names[5] = {"bg", "grid", "node", "warn", "alert"};
  for (int role = 0; role < 5; ++role) {
    if (!override_active_[role]) {
      continue;
    }
    const auto component = [&](int channel) {
      return static_cast<int>(override_colors_[role][channel] * 255.0f + 0.5f);
    };
    char hex[8];
    std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", component(0),
                  component(1), component(2));
    output << "color." << role_names[role] << "=" << hex << "\n";
  }

  for (const LaunchBox& box : boxes_) {
    output << "box." << box.name << ".command=" << box.command << "\n";
    for (const auto& env : box.envs) {
      output << "box." << box.name << ".env=" << env.first << "="
             << env.second << "\n";
    }
    for (const std::string& arg : box.args) {
      output << "box." << box.name << ".arg=" << arg << "\n";
    }
  }
  for (const auto& entry : app_args_) {
    for (const std::string& arg : entry.second) {
      output << "app_args." << entry.first << "=" << arg << "\n";
    }
  }
  for (const auto& entry : app_envs_) {
    for (const auto& env : entry.second) {
      output << "app_env." << entry.first << "=" << env.first << "="
             << env.second << "\n";
    }
  }
  for (int index = 0; index < 5; ++index) {
    if (index == kCentralIndex) {
      continue;
    }
    const int size = (index == kHeaderIndex || index == kTimelineIndex)
                         ? layout_[index].h
                         : layout_[index].w;
    output << "board." << kEngineRegionNames[index] << "=" << size << "\n";
  }
  output.close();

  // Persist command history separately (commands may contain '#' or '=').
  const std::string history_path = history_file_path(path);
  const std::size_t history_slash = history_path.find_last_of('/');
  if (history_slash != std::string::npos && history_slash > 0) {
    std::error_code ec;
    std::filesystem::create_directories(history_path.substr(0, history_slash),
                                        ec);
  }
  std::ofstream history(history_path);
  if (history) {
    for (const std::string& entry : command_history_) {
      history << entry << "\n";
    }
  }
}

std::vector<loom::platform::EventEnvelope> LoomDesktop::history_for(
    const std::string& kind, const std::string& id) const {
  std::vector<loom::platform::EventEnvelope> events;
  if (event_store_ == nullptr || id.empty()) {
    return events;
  }
  event_store_->load_events_matching(id, events);
  if (kind == "task" && task_store_ != nullptr) {
    loom::task::Task task;
    if (task_store_->load_task(id, task)) {
      for (const std::string& entry : task.history) {
        loom::platform::EventEnvelope event;
        event.event_id = "task-history-" + id + "-" +
                         std::to_string(events.size());
        event.event_type = "task.history";
        event.occurred_at_ms = task.updated_at_ms;
        event.source_id = "loom-task";
        event.payload = entry;
        events.push_back(event);
      }
    }
  }
  return events;
}

void LoomDesktop::reload_content() {
  if (object_store_ != nullptr) {
    objects_ = object_store_->load_all();
  }
  if (task_store_ != nullptr) {
    tasks_ = task_store_->load_all();
  }
  if (selected_object_id_.empty() ||
      selected_object_index() < 0) {
    selected_object_id_ = objects_.empty() ? std::string()
                                           : objects_.front().object_id;
  }
  refresh_navigation_panel();
  refresh_context_panel();
  refresh_central_panel();
  refresh_timeline_panel(true);
  update_header_hud();
}

void LoomDesktop::poll_scheduler_completion() {
  if (!scheduler_finished_.exchange(false)) {
    return;
  }
  scheduler_running_.store(false);
  std::string report;
  {
    std::lock_guard<std::mutex> lock(scheduler_mutex_);
    report = scheduler_report_;
    scheduler_report_.clear();
  }
  if (task_store_ != nullptr) {
    tasks_ = task_store_->load_all();
  }
  if (!report.empty()) {
    header_message_ = report;
    header_message_until_ = std::chrono::steady_clock::now() +
                            std::chrono::seconds(8);
    hud_page_ = 0;
    hud_page_count_ = 1;
  }
  refresh_navigation_panel();
  refresh_context_panel();
  refresh_central_panel();
  refresh_timeline_panel(true);
  update_header_hud();
}

void LoomDesktop::stop_scheduler() {
  if (scheduler_thread_.joinable()) {
    scheduler_thread_.join();
  }
  scheduler_running_.store(false);
}

void LoomDesktop::enter_command_mode() {
  if (command_mode_) {
    return;
  }
  close_help();
  close_manual();
  command_mode_ = true;
  command_buffer_.clear();
  if (spatial_panels_.size() > kCentralIndex &&
      spatial_panels_[kCentralIndex].enabled &&
      spatial_panels_[kCentralIndex].renderer != nullptr) {
    spatial_panels_[kCentralIndex].renderer->set_border_animated(false);
  }
  const int result =
      XGrabKeyboard(display_.display(), DefaultRootWindow(display_.display()),
                    False, GrabModeAsync, GrabModeAsync, CurrentTime);
  if (result != GrabSuccess && logger_) {
    logger_->warn("command mode keyboard grab failed: " +
                  std::to_string(result));
  }
  if (logger_) {
    logger_->info("command mode entered");
  }
  // Hide the embedded application so the detailed command output rendered on
  // the central panel is not covered by the client window.
  set_embedded_visible(false);
  update_command_hud();
  refresh_central_panel();
}

void LoomDesktop::leave_command_mode() {
  if (!command_mode_) {
    return;
  }
  command_mode_ = false;
  command_buffer_.clear();
  XUngrabKeyboard(display_.display(), CurrentTime);
  if (logger_) {
    logger_->info("command mode left");
  }
  // Returning from the command interface must hand the keyboard back to the
  // embedded application, otherwise typing would fall through to the root.
  set_embedded_visible(true);
  focus_embedded_application();
  update_header_hud();
  refresh_central_panel();
}

void LoomDesktop::update_command_hud() {
  update_header_hud();
  refresh_central_panel();
}

namespace {

std::string panel_base_name(const std::string& path);

}  // namespace

void LoomDesktop::open_help(const std::string& topic) {
  saved_header_height_ =
      layout_[kHeaderIndex].h > 0 ? layout_[kHeaderIndex].h : 30;
  help_topic_ = topic;
  hud_page_ = 0;
  hud_page_count_ = 1;
  layout_engine_.adjust_region(kEngineRegionNames[kHeaderIndex], 262);
  sync_layout_children();
  sync_embedded_applications();
  help_open_ = true;
  // Hold the keyboard while help is open so Esc/Enter and the DE shortcuts
  // keep working even when an embedded application owns the input focus.
  const int grab =
      XGrabKeyboard(display_.display(), DefaultRootWindow(display_.display()),
                    False, GrabModeAsync, GrabModeAsync, CurrentTime);
  if (grab != GrabSuccess && logger_) {
    logger_->warn("help keyboard grab failed: " + std::to_string(grab));
  }
  // Hide the embedded application so the help text rendered on the central
  // panel is not covered by the client window.
  set_embedded_visible(false);
  update_header_hud();
  refresh_central_panel();
  if (logger_) {
    logger_->info("help opened" + (topic.empty() ? std::string()
                                                 : " for " + topic));
  }
}

void LoomDesktop::close_help() {
  if (!help_open_) {
    return;
  }
  layout_engine_.adjust_region(kEngineRegionNames[kHeaderIndex],
                               saved_header_height_);
  sync_layout_children();
  sync_embedded_applications();
  help_open_ = false;
  hud_page_ = 0;
  hud_page_count_ = 1;
  XUngrabKeyboard(display_.display(), CurrentTime);
  set_embedded_visible(true);
  focus_embedded_application();
  update_header_hud();
  refresh_central_panel();
}

void LoomDesktop::show_feedback(const std::string& message) {
  header_message_ = message;
  header_message_until_ = std::chrono::steady_clock::now() +
                          std::chrono::seconds(6);
  hud_page_ = 0;
  hud_page_count_ = 1;
  update_header_hud();
  refresh_central_panel();
}

std::string LoomDesktop::resolve_manual_dir() const {
  if (!manual_dir_.empty()) {
    return manual_dir_;
  }
  const char* env = std::getenv("LOOM_MANUAL_DIR");
  if (env != nullptr && env[0] != '\0') {
    return expand_home(env);
  }
  std::vector<std::string> candidates;
  char cwd[4096];
  if (::getcwd(cwd, sizeof(cwd)) != nullptr) {
    candidates.push_back(std::string(cwd) + "/manual");
    candidates.push_back(std::string(cwd) + "/../manual");
    candidates.push_back(std::string(cwd) + "/../../manual");
  }
  char exe[4096];
  const ssize_t len = ::readlink("/proc/self/exe", exe, sizeof(exe) - 1);
  if (len > 0) {
    exe[len] = '\0';
    const std::string path(exe);
    const std::size_t slash = path.find_last_of('/');
    if (slash != std::string::npos) {
      const std::string dir = path.substr(0, slash);
      candidates.push_back(dir + "/../../manual");
      candidates.push_back(dir + "/manual");
    }
  }
  for (const std::string& candidate : candidates) {
    std::error_code ec;
    if (std::filesystem::is_directory(candidate, ec)) {
      return candidate;
    }
  }
  return candidates.empty() ? std::string("manual") : candidates.front();
}

std::string LoomDesktop::manual_dir() const { return resolve_manual_dir(); }

void LoomDesktop::open_manual(const std::string& chapter) {
  close_help();
  close_manual();
  const std::string dir = resolve_manual_dir();
  loom::manual::Book book;
  std::string error;
  if (!loom::manual::load_book(dir, book, error)) {
    show_feedback("手册加载失败: " + error);
    return;
  }
  const loom::manual::Chapter* found = nullptr;
  if (!chapter.empty()) {
    const std::string needle = lowered(trimmed(chapter));
    const bool numeric =
        !needle.empty() &&
        std::all_of(needle.begin(), needle.end(),
                    [](unsigned char c) { return std::isdigit(c) != 0; });
    if (numeric) {
      const int index = std::atoi(needle.c_str());
      if (index >= 0 && index < static_cast<int>(book.chapters.size())) {
        found = &book.chapters[static_cast<std::size_t>(index)];
      }
    }
    if (found == nullptr) {
      for (const loom::manual::Chapter& item : book.chapters) {
        if (lowered(item.id) == needle || lowered(item.title) == needle) {
          found = &item;
          break;
        }
      }
    }
    if (found == nullptr) {
      for (const loom::manual::Chapter& item : book.chapters) {
        if (lowered(item.id).find(needle) != std::string::npos ||
            lowered(item.title).find(needle) != std::string::npos) {
          found = &item;
          break;
        }
      }
    }
    if (found == nullptr) {
      show_feedback("手册章节不存在: " + chapter);
      return;
    }
  }
  if (found == nullptr) {
    manual_title_ = book.title;
    std::string text;
    for (std::size_t index = 0; index < book.chapters.size(); ++index) {
      text += "  " + std::to_string(index) + ". " + book.chapters[index].title +
              "  (" + book.chapters[index].id + ")\n";
    }
    text += "\n用法: manual <章节> · manual build [输出目录] · manual close";
    manual_text_ = text;
  } else {
    manual_title_ = found->title;
    manual_text_ = loom::manual::chapter_plain_text(*found);
  }
  manual_open_ = true;
  hud_page_ = 0;
  hud_page_count_ = 1;
  // Hold the keyboard while the manual is open so PageUp/PageDown/Esc keep
  // working even when an embedded application owns the input focus.
  const int grab =
      XGrabKeyboard(display_.display(), DefaultRootWindow(display_.display()),
                    False, GrabModeAsync, GrabModeAsync, CurrentTime);
  if (grab != GrabSuccess && logger_) {
    logger_->warn("manual keyboard grab failed: " + std::to_string(grab));
  }
  set_embedded_visible(false);
  update_header_hud();
  refresh_central_panel();
  record_event("desktop.manual",
               found == nullptr ? "open index" : "open " + found->id);
  if (logger_) {
    logger_->info("manual opened: " +
                  (found == nullptr ? std::string("index") : found->id));
  }
}

void LoomDesktop::close_manual() {
  if (!manual_open_) {
    return;
  }
  manual_open_ = false;
  manual_title_.clear();
  manual_text_.clear();
  hud_page_ = 0;
  hud_page_count_ = 1;
  XUngrabKeyboard(display_.display(), CurrentTime);
  set_embedded_visible(true);
  focus_embedded_application();
  update_header_hud();
  refresh_central_panel();
}

namespace {

std::vector<std::string> builtin_app_labels() {
  return {"xterm", "terminal", "vim", "nano", "htop", "top", "bash", "sh",
          "emacs", "gimp", "firefox"};
}

std::vector<std::string> split_words(const std::string& text) {
  std::vector<std::string> words;
  std::istringstream stream(text);
  std::string word;
  while (stream >> word) {
    words.push_back(word);
  }
  return words;
}

}  // namespace

std::vector<std::string> LoomDesktop::completion_candidates_for(
    const std::string& buffer) const {
  const bool trailing_space =
      !buffer.empty() && std::isspace(static_cast<unsigned char>(buffer.back()));
  std::vector<std::string> words = split_words(buffer);
  std::string prefix;
  if (!trailing_space && !words.empty()) {
    prefix = words.back();
    words.pop_back();
  }
  const std::string lowered_prefix = lowered(prefix);

  auto matches = [&lowered_prefix](const std::vector<std::string>& values) {
    std::vector<std::string> out;
    for (const std::string& value : values) {
      if (lowered(value).rfind(lowered_prefix, 0) == 0) {
        out.push_back(value);
      }
    }
    // Shorter / more specific matches first (app before approve).
    std::sort(out.begin(), out.end(), [](const std::string& a,
                                         const std::string& b) {
      if (a.size() != b.size()) {
        return a.size() < b.size();
      }
      return a < b;
    });
    return out;
  };

  // No command yet: complete command names from the unified registry.
  if (words.empty()) {
    std::vector<std::string> names;
    for (const CommandSpec& spec : command_specs()) {
      names.emplace_back(spec.name);
    }
    return matches(names);
  }

  const std::string command = lowered(words.front());
  const CommandSpec* spec = find_command_spec(command);
  if (spec == nullptr) {
    return {};
  }

  // Subcommand position (second word) when the command declares subcommands.
  if (words.size() == 1 && !spec->subcommands.empty()) {
    std::vector<std::string> names;
    for (const CommandSub& item : spec->subcommands) {
      names.push_back(item.name);
    }
    return matches(names);
  }

  // Parameter completion by declared type.
  const std::string completer = spec->completer;
  if (completer == "app") {
    std::vector<std::string> names = builtin_app_labels();
    for (const LaunchBox& box : boxes_) {
      names.push_back(box.name);
    }
    names.push_back("close");
    return matches(names);
  }
  if (completer == "object") {
    std::vector<std::string> names;
    for (const loom::object::Object& object : objects_) {
      names.push_back(panel_base_name(object.path));
      names.push_back(object.object_id);
    }
    return matches(names);
  }
  if (completer == "task") {
    std::vector<std::string> names;
    for (const loom::task::Task& task : tasks_) {
      names.push_back(task.task_id);
      names.push_back(task.identity);
    }
    return matches(names);
  }
  if (completer == "box") {
    std::vector<std::string> names;
    for (const LaunchBox& box : boxes_) {
      names.push_back(box.name);
    }
    return matches(names);
  }
  if (completer == "box_action") {
    if (words.size() == 1) {
      std::vector<std::string> names;
      for (const LaunchBox& box : boxes_) {
        names.push_back(box.name);
      }
      return matches(names);
    }
    if (words.size() == 2) {
      return matches({"create", "env", "cmd", "arg", "run", "show", "del"});
    }
    return {};
  }
  if (completer == "timeline") {
    if (words.size() == 1) {
      return matches({"replay", "zoom", "pan", "select", "now"});
    }
    if (words.size() == 2) {
      if (words[1] == "replay") {
        return matches({"on", "off"});
      }
      if (words[1] == "zoom") {
        return matches({"in", "out"});
      }
      if (words[1] == "pan") {
        return matches({"left", "right"});
      }
    }
    return {};
  }
  if (completer == "history") {
    if (words.size() == 1) {
      return matches({"object", "task"});
    }
    return {};
  }
  if (completer == "layout_region") {
    if (words.size() == 1) {
      return matches({"header", "navigation", "central", "context", "timeline"});
    }
    return {};
  }
  if (completer == "style") {
    return matches({"dark", "neon", "paper"});
  }
  if (completer == "speed") {
    return matches({"off", "slow", "normal", "fast"});
  }
  if (completer == "central") {
    return matches({"full", "half"});
  }
  if (completer == "dock") {
    return matches({"left", "center", "right"});
  }
  if (completer == "color") {
    if (words.size() == 1) {
      return matches({"bg", "grid", "node", "warn", "alert", "reset"});
    }
    return {};
  }
  if (completer == "manual") {
    std::vector<std::string> names = {"build", "close"};
    loom::manual::Book book;
    std::string error;
    if (loom::manual::load_book(resolve_manual_dir(), book, error)) {
      for (const loom::manual::Chapter& chapter : book.chapters) {
        names.push_back(chapter.id);
      }
    }
    return matches(names);
  }
  if (completer == "path") {
    // File-system completion for the current token.
    std::string base = prefix.empty() ? std::string(".") : prefix;
    std::string dir = ".";
    std::string leaf = base;
    const std::size_t slash = base.find_last_of('/');
    if (slash != std::string::npos) {
      dir = base.substr(0, slash);
      if (dir.empty()) {
        dir = "/";
      }
      leaf = base.substr(slash + 1);
    }
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& entry :
         std::filesystem::directory_iterator(dir, ec)) {
      const std::string name = entry.path().filename().string();
      if (lowered(name).rfind(lowered(leaf), 0) == 0) {
        names.push_back(name);
      }
    }
    std::sort(names.begin(), names.end());
    return names;
  }
  return {};
}

void LoomDesktop::show_completion_candidates() {
  std::string text = "补全候选: ";
  for (std::size_t index = 0; index < completion_candidates_.size(); ++index) {
    if (index != 0) {
      text += " · ";
    }
    if (index == completion_index_) {
      text += "[" + completion_candidates_[index] + "]";
    } else {
      text += completion_candidates_[index];
    }
  }
  header_message_ = text;
  header_message_until_ = std::chrono::steady_clock::now() +
                          std::chrono::seconds(6);
  hud_page_ = 0;
  hud_page_count_ = 1;
  update_header_hud();
}

void LoomDesktop::apply_completion(const std::string& buffer) {
  completion_candidates_ = completion_candidates_for(buffer);
  completion_index_ = 0;
  completion_base_ = buffer;
  completion_prefix_.clear();
  if (completion_candidates_.empty()) {
    completion_candidates_.clear();
    return;
  }
  const bool trailing_space =
      !buffer.empty() && std::isspace(static_cast<unsigned char>(buffer.back()));
  std::vector<std::string> words = split_words(buffer);
  std::string prefix;
  if (!trailing_space && !words.empty()) {
    prefix = words.back();
    words.pop_back();
  }
  completion_prefix_ = prefix;
  if (completion_candidates_.size() == 1) {
    std::string rebuilt;
    for (const std::string& word : words) {
      rebuilt += word;
      rebuilt += ' ';
    }
    rebuilt += completion_candidates_.front();
    command_buffer_ = rebuilt;
    completion_candidates_.clear();
    update_command_hud();
    return;
  }
  show_completion_candidates();
}


void LoomDesktop::run_desktop_command(const std::string& line) {
  if (logger_) {
    logger_->info("command: " + line);
  }
  close_help();
  close_manual();
  std::istringstream input(line);
  std::string command_token;
  input >> command_token;
  // Bracket attribute syntax: `app[<name>] ...` is dispatched as the `app`
  // command with the bracket attribute carried separately.
  std::string command = command_token;
  std::string bracket_attr;
  const std::size_t bracket_pos = command_token.find('[');
  if (bracket_pos != std::string::npos) {
    command = command_token.substr(0, bracket_pos);
    const std::size_t close_pos = command_token.find(']', bracket_pos);
    if (close_pos != std::string::npos) {
      bracket_attr = command_token.substr(bracket_pos + 1,
                                          close_pos - bracket_pos - 1);
    }
  }
  command = lowered(command);
  auto feedback = [this](const std::string& message) {
    show_feedback(message);
  };
  if (command.empty()) {
    return;
  }
  if (command == "help") {
    std::string topic;
    std::getline(input, topic);
    open_help(trimmed(topic));
  } else if (command == "reload") {
    rescan_workspace();
    reload_content();
    record_event("desktop.reload", "workspace=" + workspace_root_);
    feedback("已重载对象、任务与时间轴");
  } else if (command == "style" || command == "theme") {
    std::string value;
    input >> value;
    value = lowered(value);
    if (value == "neon") {
      apply_theme(1);
    } else if (value == "paper") {
      apply_theme(2);
    } else if (value == "dark" || value.empty()) {
      apply_theme(0);
    } else {
      feedback("未知样式: " + value);
      return;
    }
    save_profile();
    feedback("样式已应用: " + value);
    record_event("desktop.style", "style=" + value);
  } else if (command == "speed") {
    std::string value;
    input >> value;
    value = lowered(value);
    if (value == "off") {
      set_camera_speed_scale(0.0);
    } else if (value == "slow") {
      set_camera_speed_scale(0.35);
    } else if (value == "fast") {
      set_camera_speed_scale(2.5);
    } else if (value == "normal" || value.empty()) {
      set_camera_speed_scale(1.0);
    } else {
      feedback("未知速度: " + value);
      return;
    }
    save_profile();
    feedback("动画速度已设置: " + value);
    record_event("desktop.speed", "speed=" + value);
  } else if (command == "scan") {
    std::string value;
    std::getline(input, value);
    value = trimmed(value);
    if (!value.empty()) {
      const std::string root = resolved_path(value);
      if (::access(root.c_str(), X_OK) != 0) {
        feedback("扫描路径不可用: " + value);
        return;
      }
      workspace_root_ = root;
    }
    if (workspace_root_.empty()) {
      feedback("没有可扫描的工作区");
      return;
    }
    save_profile();
    rescan_workspace();
    reload_content();
    feedback("工作区已扫描: " + workspace_root_);
    record_event("desktop.scan", "root=" + workspace_root_);
  } else if (command == "status") {
    const char* theme_name =
        theme_ == 1 ? "neon" : theme_ == 2 ? "paper" : "dark";
    feedback("状态 · " + std::string(theme_name) + " · 速度 x" +
             std::to_string(camera_speed_scale_) + " · 扫描 " +
             workspace_root_ + " · HUD字号 " +
             std::to_string(hud_text_font_size_) + "px");
  } else if (command == "objects" || command == "search") {
    std::string query;
    std::getline(input, query);
    query = trimmed(query);
    if (object_store_ == nullptr) {
      feedback("对象存储不可用");
      return;
    }
    objects_ = object_store_->load_all();
    if (query.empty()) {
      selected_object_id_ = objects_.empty() ? std::string()
                                             : objects_.front().object_id;
      refresh_navigation_panel();
      refresh_context_panel();
      refresh_central_panel();
      feedback("对象总数: " + std::to_string(objects_.size()));
      return;
    }
    std::vector<std::string> matches = object_store_->search(query);
    int found = -1;
    for (std::size_t index = 0; index < objects_.size(); ++index) {
      if (std::find(matches.begin(), matches.end(),
                    objects_[index].object_id) != matches.end()) {
        found = static_cast<int>(index);
        break;
      }
    }
    if (found < 0) {
      feedback("未找到对象: " + query);
      return;
    }
    selected_object_id_ = objects_[found].object_id;
    refresh_navigation_panel();
    refresh_context_panel();
    refresh_central_panel();
    feedback("选中对象: " + panel_base_name(objects_[found].path));
  } else if (command == "select") {
    std::string value;
    std::getline(input, value);
    value = trimmed(value);
    if (objects_.empty()) {
      feedback("没有可选择的对象");
      return;
    }
    if (value.empty() || value == "next") {
      select_relative_object(1);
    } else if (value == "prev") {
      select_relative_object(-1);
    } else {
      bool numeric = !value.empty() &&
                     std::all_of(value.begin(), value.end(), [](unsigned char c) {
                       return std::isdigit(c) != 0;
                     });
      int found = -1;
      if (numeric) {
        const int index = std::atoi(value.c_str());
        if (index >= 0 && index < static_cast<int>(objects_.size())) {
          found = index;
        }
      } else {
        for (std::size_t index = 0; index < objects_.size(); ++index) {
          if (objects_[index].path.find(value) != std::string::npos ||
              objects_[index].source.find(value) != std::string::npos) {
            found = static_cast<int>(index);
            break;
          }
        }
      }
      if (found < 0) {
        feedback("对象不存在: " + value);
        return;
      }
      selected_object_id_ = objects_[found].object_id;
    }
    refresh_navigation_panel();
    refresh_context_panel();
    refresh_central_panel();
    const int selected_index = selected_object_index();
    feedback("已选择: " +
             (selected_index >= 0
                  ? panel_base_name(objects_[selected_index].path)
                  : std::string("无")));
  } else if (command == "tasks") {
    tasks_ = task_store_ != nullptr ? task_store_->load_all()
                                   : std::vector<loom::task::Task>{};
    int running = 0;
    int completed = 0;
    int failed = 0;
    for (const loom::task::Task& task : tasks_) {
      switch (task.state) {
        case loom::task::TaskState::Running:
        case loom::task::TaskState::Queued:
          ++running;
          break;
        case loom::task::TaskState::Completed:
          ++completed;
          break;
        case loom::task::TaskState::Failed:
        case loom::task::TaskState::Timeout:
        case loom::task::TaskState::Cancelled:
          ++failed;
          break;
        default:
          break;
      }
    }
    feedback("任务 " + std::to_string(tasks_.size()) + " · 进行中 " +
             std::to_string(running) + " · 完成 " +
             std::to_string(completed) + " · 失败 " + std::to_string(failed));
    refresh_timeline_panel(true);
  } else if (command == "task") {
    std::string value;
    std::getline(input, value);
    value = trimmed(value);
    if (task_store_ == nullptr) {
      feedback("任务存储不可用");
      return;
    }
    tasks_ = task_store_->load_all();
    const loom::task::Task* found = nullptr;
    for (const loom::task::Task& task : tasks_) {
      if (task.task_id == value || task.identity == value) {
        found = &task;
        break;
      }
    }
    if (found == nullptr) {
      feedback("任务不存在: " + value);
      return;
    }
    feedback(found->task_id + " · " + loom::task::to_string(found->state) +
             " · " + found->description);
  } else if (command == "request") {
    std::string text;
    std::getline(input, text);
    text = trimmed(text);
    if (text.empty()) {
      feedback("用法: request <文本>，例如 request open task t1");
      return;
    }
    if (brain_ == nullptr) {
      feedback("Brain 服务不可用");
      return;
    }
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    const std::string correlation_id =
        "corr-" + std::to_string(now_ms) + "-" +
        std::to_string(++event_counter_);
    const std::string causation_id =
        record_event("desktop.request", "request=" + text,
                     loom::platform::Severity::Info, correlation_id, "");
    const auto result = brain_->submit_request(text, correlation_id,
                                               causation_id);
    if (task_store_ != nullptr) {
      tasks_ = task_store_->load_all();
    }
    if (result.status == "proposed") {
      feedback("已生成任务提案: " + result.task_id + " · " + result.detail);
    } else if (result.status == "asked") {
      feedback("需要澄清: " + result.question_id + " · " + result.detail);
    } else {
      feedback("请求失败: " + result.status + " · " + result.detail);
    }
    refresh_navigation_panel();
    refresh_context_panel();
    refresh_central_panel();
    refresh_timeline_panel(true);
    update_header_hud();
  } else if (command == "questions") {
    if (question_store_ == nullptr) {
      feedback("问题存储不可用");
      return;
    }
    std::vector<loom::platform::UserQuestion> pending;
    question_store_->load_by_status("pending", pending);
    if (pending.empty()) {
      feedback("没有待回答问题");
      return;
    }
    std::string text;
    for (const auto& question : pending) {
      if (!text.empty()) {
        text += " · ";
      }
      text += question.question_id + ": " + question.question;
    }
    feedback(text);
  } else if (command == "answer") {
    std::string question_id;
    input >> question_id;
    std::string answer;
    std::getline(input, answer);
    answer = trimmed(answer);
    if (question_id.empty() || answer.empty()) {
      feedback("用法: answer <问题ID> <文本>");
      return;
    }
    if (brain_ == nullptr) {
      feedback("Brain 服务不可用");
      return;
    }
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    const std::string correlation_id =
        "corr-" + std::to_string(now_ms) + "-" +
        std::to_string(++event_counter_);
    const std::string causation_id =
        record_event("desktop.answer", "question_id=" + question_id,
                     loom::platform::Severity::Info, correlation_id, "");
    if (brain_->answer_question(question_id, answer, correlation_id,
                                causation_id)) {
      if (task_store_ != nullptr) {
        tasks_ = task_store_->load_all();
      }
      feedback("回答已记录，并继续生成任务提案");
      refresh_timeline_panel(true);
    } else {
      feedback("回答失败或问题不存在: " + question_id);
    }
  } else if (command == "approve") {
    std::string task_id;
    std::getline(input, task_id);
    task_id = trimmed(task_id);
    if (task_id.empty()) {
      feedback("用法: approve <任务ID>");
      return;
    }
    if (task_store_ == nullptr) {
      feedback("任务存储不可用");
      return;
    }
    loom::task::Task task;
    if (!task_store_->load_task(task_id, task)) {
      feedback("任务不存在: " + task_id);
      return;
    }
    if (task.state == loom::task::TaskState::Approved ||
        task.state == loom::task::TaskState::Queued ||
        task.state == loom::task::TaskState::Running ||
        task.state == loom::task::TaskState::Completed) {
      feedback("任务已授权或已进入执行: " + task_id);
      return;
    }
    if (task.state != loom::task::TaskState::Draft &&
        task.state != loom::task::TaskState::Validating &&
        task.state != loom::task::TaskState::Ready) {
      feedback("当前状态不能授权: " +
               std::string(loom::task::to_string(task.state)));
      return;
    }
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    const std::string correlation_id =
        "corr-" + std::to_string(now_ms) + "-" +
        std::to_string(++event_counter_);
    auto transition = [&](loom::task::TaskState from,
                          loom::task::TaskState to,
                          const std::string& reason) {
      const std::string event_id =
          "task-approve-" + task_id + "-" + std::to_string(now_ms) + "-" +
          std::to_string(++event_counter_);
      return task_store_->transition_task(task_id, from, to, reason, "desktop",
                                          event_id, correlation_id, "");
    };
    bool ok = true;
    if (task.state == loom::task::TaskState::Draft) {
      ok = transition(loom::task::TaskState::Draft,
                      loom::task::TaskState::Validating, "user approval");
    }
    if (ok && task.state != loom::task::TaskState::Ready) {
      ok = transition(loom::task::TaskState::Validating,
                      loom::task::TaskState::Ready, "validation passed");
    }
    if (ok) {
      ok = transition(loom::task::TaskState::Ready,
                      loom::task::TaskState::Approved, "user approved");
    }
    if (!ok) {
      feedback("授权失败: " + task_id);
      return;
    }
    record_event("desktop.approve", "task_id=" + task_id,
                 loom::platform::Severity::Info, correlation_id, "");
    tasks_ = task_store_->load_all();
    feedback("任务已授权: " + task_id + " · 可执行");
    refresh_timeline_panel(true);
  } else if (command == "cancel") {
    std::string task_id;
    std::getline(input, task_id);
    task_id = trimmed(task_id);
    if (task_id.empty()) {
      feedback("用法: cancel <任务ID>");
      return;
    }
    if (task_store_ == nullptr) {
      feedback("任务存储不可用");
      return;
    }
    loom::task::Task task;
    if (!task_store_->load_task(task_id, task)) {
      feedback("任务不存在: " + task_id);
      return;
    }
    if (task.state == loom::task::TaskState::Cancelled ||
        task.state == loom::task::TaskState::Completed) {
      feedback("任务已结束: " + task_id + " · " +
               loom::task::to_string(task.state));
      return;
    }
    if (scheduler_ != nullptr && scheduler_->cancel(task_id)) {
      tasks_ = task_store_->load_all();
      loom::task::Task cancelled;
      task_store_->load_task(task_id, cancelled);
      const bool running = cancelled.state == loom::task::TaskState::Running;
      feedback(running ? "已发送取消信号: " + task_id
                       : "任务已取消: " + task_id);
      refresh_navigation_panel();
      refresh_context_panel();
      refresh_central_panel();
      refresh_timeline_panel(true);
      return;
    }
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    const std::string correlation_id =
        "corr-" + std::to_string(now_ms) + "-" +
        std::to_string(++event_counter_);
    const std::string event_id =
        "task-cancel-" + task_id + "-" + std::to_string(now_ms) + "-" +
        std::to_string(++event_counter_);
    if (task_store_->transition_task(task_id, task.state,
                                     loom::task::TaskState::Cancelled,
                                     "cancelled by user", "desktop", event_id,
                                     correlation_id, "")) {
      record_event("desktop.cancel", "task_id=" + task_id,
                   loom::platform::Severity::Info, correlation_id, "");
      tasks_ = task_store_->load_all();
      feedback("任务已取消: " + task_id);
      refresh_navigation_panel();
      refresh_context_panel();
      refresh_central_panel();
      refresh_timeline_panel(true);
      return;
    }
    feedback("无法取消任务: " + task_id + " · " +
             loom::task::to_string(task.state));
  } else if (command == "run") {
    if (scheduler_ == nullptr || task_store_ == nullptr) {
      feedback("调度服务不可用");
      return;
    }
    if (scheduler_running_.exchange(true)) {
      feedback("调度任务正在后台执行");
      return;
    }
    std::string timeout_text;
    input >> timeout_text;
    int64_t timeout_ms = 0;
    if (!timeout_text.empty()) {
      timeout_ms = std::atoll(timeout_text.c_str());
      if (timeout_ms < 0 || timeout_ms > 3600000) {
        feedback("超时时间需在 0-3600000 毫秒之间");
        return;
      }
    }
    const auto tasks = task_store_->load_all();
    bool submitted = false;
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    for (const auto& task : tasks) {
      if (task.state != loom::task::TaskState::Approved) {
        continue;
      }
      loom::schedule::ExecutionRequest request;
      request.task_id = task.task_id;
      request.worker_name = task.execution.empty() ? "object_lookup"
                                                   : task.execution;
      request.execution_type = request.worker_name;
      request.request_text = task.description;
      request.priority = task.priority;
      request.created_at_ms = task.created_at_ms;
      request.parameters = parse_task_parameters(task.parameters);
      request.correlation_id =
          "run-" + std::to_string(now_ms) + "-" + task.task_id;
      request.causation_id = "";
      request.timeout_ms = timeout_ms;
      if (scheduler_->submit(request)) {
        submitted = true;
      }
    }
    if (!submitted) {
      scheduler_running_.store(false);
      feedback("没有已授权任务；请先 request 然后 approve");
      return;
    }
    scheduler_finished_.store(false);
    {
      std::lock_guard<std::mutex> lock(scheduler_mutex_);
      scheduler_report_.clear();
    }
    if (scheduler_thread_.joinable()) {
      scheduler_thread_.join();
    }
    scheduler_thread_ = std::thread([this]() {
      const auto report = scheduler_->run_until_idle();
      {
        std::lock_guard<std::mutex> lock(scheduler_mutex_);
        scheduler_report_ = "调度完成 · completed=" +
                            std::to_string(report.completed) +
                            " failed=" + std::to_string(report.failed) +
                            " timeout=" + std::to_string(report.timeout) +
                            " recovery=" +
                            std::to_string(report.recovery_required);
      }
      scheduler_finished_.store(true);
    });
    feedback("已提交后台调度，任务完成后时间轴会自动刷新");
  } else if (command == "events") {
    int count = 10;
    input >> count;
    count = std::max(1, std::min(50, count));
    if (event_store_ == nullptr) {
      feedback("事件存储不可用");
      return;
    }
    std::vector<loom::platform::EventEnvelope> events;
    event_store_->load_events(count, events);
    std::string text;
    for (const auto& event : events) {
      if (!text.empty()) {
        text += " · ";
      }
      text += event.event_type;
      if (!event.correlation_id.empty()) {
        text += "[" + event.correlation_id + "]";
      }
    }
    feedback(text.empty() ? "没有事件" : text);
  } else if (command == "history") {
    std::string kind;
    input >> kind;
    std::string id;
    std::getline(input, id);
    id = trimmed(id);
    kind = lowered(trimmed(kind));
    if ((kind != "object" && kind != "task") || id.empty()) {
      feedback("用法: history object|task <ID>");
      return;
    }
    const auto events = history_for(kind, id);
    std::string text;
    for (const auto& event : events) {
      if (!text.empty()) text += " · ";
      text += event.event_type;
      if (!event.payload.empty()) text += "[" + event.payload + "]";
    }
    if (text.size() > 180) {
      text = text.substr(0, 180) + " ...";
    }
    feedback(events.empty() ? "没有历史记录: " + id
                            : kind + " " + id + " · " + text);
    refresh_timeline_panel(true);
  } else if (command == "close" || command == "quit") {
    close_embedded_applications();
    save_profile();
    record_event("desktop.app", "close");
    feedback("已关闭中央嵌入应用");
    return;
  } else if (command == "app") {
    std::string rest;
    std::getline(input, rest);
    rest = trimmed(rest);
    // Re-attach the bracket attribute so `app[<name>] ...` is parsed below.
    if (!bracket_attr.empty()) {
      rest = "[" + bracket_attr + "]" + (rest.empty() ? "" : " " + rest);
    }
    // Bracket syntax: app[<name>] <subcommand> [args...]
    // Legacy syntax: app <name> [args...]
    std::string label;
    std::string after;
    if (!rest.empty() && rest.front() == '[') {
      const std::size_t close = rest.find(']');
      if (close == std::string::npos) {
        feedback("用法: app[<名称>] [参数...]");
        return;
      }
      label = lowered(trimmed(rest.substr(1, close - 1)));
      after = trimmed(rest.substr(close + 1));
    } else {
      std::istringstream tokens(rest);
      tokens >> label;
      label = lowered(label);
      std::string token;
      while (tokens >> token) {
        if (!after.empty()) after += ' ';
        after += token;
      }
    }
    if (label.empty()) {
      feedback("用法: app[<名称>] [参数...] | app close | app args <名称> [参数...]");
      return;
    }
    if (label == "close" || label == "none") {
      close_embedded_applications();
      save_profile();
      record_event("desktop.app", "close");
      feedback("已关闭中央嵌入应用");
      return;
    }
    // Split the subcommand (first token) from its arguments.
    std::string sub;
    std::string sub_rest;
    {
      std::istringstream tokens(after);
      tokens >> sub;
      sub = lowered(sub);
      std::string token;
      while (tokens >> token) {
        if (!sub_rest.empty()) sub_rest += ' ';
        sub_rest += token;
      }
    }
    // `app[<name>] env` lists the effective environment; `env KEY=VALUE`
    // sets per-application environment variables.
    if (sub == "env") {
      if (sub_rest.empty()) {
        std::string text = "环境变量 · " + label + "\n";
        const auto app_it = app_envs_.find(label);
        if (app_it != app_envs_.end() && !app_it->second.empty()) {
          for (const auto& env : app_it->second) {
            text += "  [应用] " + env.first + "=" + env.second + "\n";
          }
        } else {
          text += "  [应用] (无)\n";
        }
        const LaunchBox* box = find_box(label);
        if (box != nullptr && !box->envs.empty()) {
          for (const auto& env : box->envs) {
            text += "  [盒子] " + env.first + "=" + env.second + "\n";
          }
        }
        static const char* kKeys[] = {"PATH", "HOME", "USER", "SHELL",
                                      "DISPLAY", "LANG", "TERM", "PWD",
                                      "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME"};
        for (const char* key : kKeys) {
          const char* value = std::getenv(key);
          if (value != nullptr) {
            text += std::string("  [继承] ") + key + "=" + value + "\n";
          }
        }
        if (!text.empty() && text.back() == '\n') text.pop_back();
        feedback(text);
        return;
      }
      std::istringstream pairs(sub_rest);
      std::string pair;
      int updated = 0;
      while (pairs >> pair) {
        const std::size_t equals = pair.find('=');
        std::string key_env;
        std::string value_env;
        if (equals != std::string::npos) {
          key_env = trimmed(pair.substr(0, equals));
          value_env = trimmed(pair.substr(equals + 1));
        } else {
          std::string separate_value;
          if (!(pairs >> separate_value)) continue;
          key_env = pair;
          value_env = separate_value;
        }
        if (key_env.empty()) continue;
        bool replaced = false;
        for (auto& env : app_envs_[label]) {
          if (env.first == key_env) {
            env.second = value_env;
            replaced = true;
            break;
          }
        }
        if (!replaced) {
          app_envs_[label].emplace_back(key_env, value_env);
        }
        ++updated;
      }
      if (updated == 0) {
        feedback("用法: app[<名称>] env KEY=VALUE [KEY2=VALUE2]");
        return;
      }
      save_profile();
      feedback("环境变量已设置: " + label + " (" + std::to_string(updated) + ")");
      return;
    }
    // `app[<name>] switch|activate` switches the visible central app.
    if (sub == "switch" || sub == "activate") {
      if (application_host_ != nullptr && application_host_->find(label) != nullptr) {
        application_host_->activate(label);
        central_app_ = label;
        save_profile();
        focus_embedded_application();
        record_event("desktop.app", "switch app=" + label);
        feedback("已切换到应用: " + label);
      } else {
        feedback("应用尚未嵌入: " + label);
      }
      return;
    }
    // `app[<name>] hide` hides one embedded app without destroying it.
    if (sub == "hide") {
      if (application_host_ != nullptr && application_host_->find(label) != nullptr) {
        application_host_->hide(label, true);
        record_event("desktop.app", "hide app=" + label);
        feedback("已隐藏应用: " + label);
      } else {
        feedback("应用尚未嵌入: " + label);
      }
      return;
    }
    // `app[<name>] restore` restores one hidden app.
    if (sub == "restore") {
      if (application_host_ != nullptr && application_host_->find(label) != nullptr) {
        application_host_->hide(label, false);
        application_host_->activate(label);
        central_app_ = label;
        save_profile();
        record_event("desktop.app", "show app=" + label);
        feedback("已恢复应用: " + label);
      } else {
        feedback("应用尚未嵌入: " + label);
      }
      return;
    }
    // `app[<name>] close` closes one embedded application.
    if (sub == "close" || sub == "none") {
      if (application_host_ != nullptr && application_host_->find(label) != nullptr) {
        application_host_->close(label);
        record_event("desktop.app", "close app=" + label);
        feedback("已请求关闭应用: " + label);
      } else {
        close_embedded_applications();
        save_profile();
        record_event("desktop.app", "close");
        feedback("已关闭中央嵌入应用");
      }
      return;
    }
    // `app[<name>] show` prints the effective launch configuration.
    if (sub == "show") {
      std::string text = "应用 · " + label + "\n";
      const auto args_it = app_args_.find(label);
      if (args_it != app_args_.end()) {
        std::string joined;
        for (const std::string& arg : args_it->second) {
          if (!joined.empty()) joined += " ";
          joined += arg;
        }
        text += "  [参数] " + joined + "\n";
      } else {
        text += "  [参数] (默认)\n";
      }
      const auto env_it = app_envs_.find(label);
      if (env_it != app_envs_.end() && !env_it->second.empty()) {
        for (const auto& env : env_it->second) {
          text += "  [环境] " + env.first + "=" + env.second + "\n";
        }
      } else {
        text += "  [环境] (无)\n";
      }
      if (!text.empty() && text.back() == '\n') text.pop_back();
      feedback(text);
      return;
    }
    // `app[<name>] args [args...]` configures persistent launch arguments.
    if (sub == "args") {
      if (sub_rest.empty()) {
        const auto it = app_args_.find(label);
        if (it == app_args_.end()) {
          feedback("app args " + label + " = (默认)");
        } else {
          std::string joined;
          for (const std::string& arg : it->second) {
            if (!joined.empty()) joined += " ";
            joined += arg;
          }
          feedback("app args " + label + " = " + joined);
        }
        return;
      }
      if (sub_rest == "clear") {
        app_args_.erase(label);
        save_profile();
        feedback("app args " + label + " 已恢复默认");
        return;
      }
      std::vector<std::string> args;
      std::istringstream tokens(sub_rest);
      std::string token;
      while (tokens >> token) args.push_back(token);
      app_args_[label] = args;
      save_profile();
      feedback("app args " + label + " = " + sub_rest);
      return;
    }
    // Legacy `app args <name> [args...]` form.
    if (label == "args") {
      std::istringstream tokens(after);
      std::string app_name;
      tokens >> app_name;
      app_name = lowered(app_name);
      if (app_name.empty()) {
        feedback("用法: app args <名称> [参数...] | app args <名称> clear");
        return;
      }
      std::vector<std::string> args;
      std::string token;
      while (tokens >> token) args.push_back(token);
      if (args.empty()) {
        const auto it = app_args_.find(app_name);
        if (it == app_args_.end()) {
          feedback("app args " + app_name + " = (默认)");
        } else {
          std::string joined;
          for (const std::string& arg : it->second) {
            if (!joined.empty()) joined += " ";
            joined += arg;
          }
          feedback("app args " + app_name + " = " + joined);
        }
        return;
      }
      if (args.size() == 1 && args.front() == "clear") {
        app_args_.erase(app_name);
        save_profile();
        feedback("app args " + app_name + " 已恢复默认");
        return;
      }
      app_args_[app_name] = args;
      save_profile();
      std::string joined;
      for (const std::string& arg : args) {
        if (!joined.empty()) joined += " ";
        joined += arg;
      }
      feedback("app args " + app_name + " = " + joined);
      return;
    }
    // Default: launch the application with one-shot arguments.
    std::vector<std::string> launch_args;
    std::istringstream tokens(after);
    std::string token;
    while (tokens >> token) launch_args.push_back(token);
    embed_application(label, launch_args);
    central_app_ = label;
    save_profile();
    feedback("已请求嵌入应用: " + label +
             (after.empty() ? std::string() : " " + after));
  } else if (command == "apps") {
    feedback("内置应用: xterm · vim · nano · htop · top · bash · emacs · gimp · firefox");
  } else if (command == "boxes") {
    if (boxes_.empty()) {
      feedback("没有启动盒");
    } else {
      std::string names;
      for (const LaunchBox& box : boxes_) {
        if (!names.empty()) {
          names += " · ";
        }
        names += box.name;
      }
      feedback("启动盒: " + names);
    }
  } else if (command == "box") {
    std::string name;
    input >> name;
    name = trimmed(lowered(name));
    std::string action;
    input >> action;
    action = lowered(trimmed(action));
    std::string rest;
    std::getline(input, rest);
    rest = trimmed(rest);
    if (name.empty() || action.empty()) {
      feedback("用法: box <名称> create|env|cmd|run|show|del");
      return;
    }
    if (action == "create") {
      ensure_box(name);
      save_profile();
      record_event("desktop.box", "create " + name);
      feedback("启动盒已创建: " + name);
    } else if (action == "env") {
      LaunchBox& box = ensure_box(name);
      std::istringstream pairs(rest);
      std::string pair;
      int updated = 0;
      while (pairs >> pair) {
        const std::size_t equals = pair.find('=');
        std::string key_env;
        std::string value_env;
        if (equals != std::string::npos) {
          key_env = trimmed(pair.substr(0, equals));
          value_env = trimmed(pair.substr(equals + 1));
        } else {
          std::string separate_value;
          if (!(pairs >> separate_value)) {
            continue;
          }
          key_env = pair;
          value_env = separate_value;
        }
        bool replaced = false;
        for (auto& env : box.envs) {
          if (env.first == key_env) {
            env.second = value_env;
            replaced = true;
            break;
          }
        }
        if (!replaced) {
          box.envs.emplace_back(key_env, value_env);
        }
        ++updated;
      }
      if (updated == 0) {
        feedback("用法: box <名称> env KEY=VALUE [KEY2=VALUE2]");
        return;
      }
      save_profile();
      record_event("desktop.box", "env " + name + " " + rest);
      feedback("环境变量已设置: " + name + " (" + std::to_string(updated) +
               ")");
    } else if (action == "cmd") {
      std::istringstream tokens(rest);
      std::string program;
      tokens >> program;
      if (program.empty()) {
        feedback("用法: box <名称> cmd <程序> [参数...]");
        return;
      }
      LaunchBox& box = ensure_box(name);
      box.command = program;
      box.args.clear();
      std::string argument;
      while (tokens >> argument) {
        box.args.push_back(argument);
      }
      save_profile();
      record_event("desktop.box", "cmd " + name + " " + rest);
      feedback("启动命令已设置: " + name + " -> " + rest);
    } else if (action == "arg") {
      if (rest.empty()) {
        feedback("用法: box <名称> arg <参数...>");
        return;
      }
      LaunchBox& box = ensure_box(name);
      std::istringstream tokens(rest);
      std::string argument;
      int appended = 0;
      while (tokens >> argument) {
        box.args.push_back(argument);
        ++appended;
      }
      save_profile();
      record_event("desktop.box", "arg " + name + " " + rest);
      feedback("启动参数已追加: " + name + " (" + std::to_string(appended) +
               ")");
    } else if (action == "show") {
      const LaunchBox* box = find_box(name);
      if (box == nullptr) {
        feedback("启动盒不存在: " + name);
        return;
      }
      std::string args;
      for (const std::string& argument : box->args) {
        args += argument;
        args += ' ';
      }
      std::string envs;
      for (const auto& env : box->envs) {
        envs += env.first;
        envs += '=';
        envs += env.second;
        envs += ' ';
      }
      feedback("盒子 " + box->name + " · 命令=" + box->command + " · 参数=" +
               args + " · 环境=" + envs);
    } else if (action == "run") {
      if (find_box(name) == nullptr) {
        feedback("启动盒不存在: " + name);
        return;
      }
      embed_application(name);
      record_event("desktop.box", "run " + name);
      feedback("已按启动盒启动: " + name);
    } else if (action == "del") {
      bool removed = false;
      for (std::size_t index = 0; index < boxes_.size(); ++index) {
        if (boxes_[index].name == name) {
          boxes_.erase(boxes_.begin() +
                       static_cast<std::vector<LaunchBox>::difference_type>(
                           index));
          removed = true;
          break;
        }
      }
      if (!removed) {
        feedback("启动盒不存在: " + name);
        return;
      }
      save_profile();
      record_event("desktop.box", "del " + name);
      feedback("启动盒已删除: " + name);
    } else {
      feedback("盒子操作: create · env · cmd · run · show · del");
    }
  } else if (command == "layout") {
    std::string region;
    input >> region;
    region = lowered(trimmed(region));
    std::string value;
    input >> value;
    value = trimmed(value);
    if (region.empty()) {
      feedback("用法: layout <header|navigation|central|context|timeline> <像素>");
      return;
    }
    if (value.empty()) {
      std::string sizes;
      for (int index = 0; index < 5; ++index) {
        sizes += kLayoutNames[index];
        sizes += '=';
        sizes += std::to_string(layout_[index].w);
        sizes += 'x';
        sizes += std::to_string(layout_[index].h);
        if (index != 4) {
          sizes += " · ";
        }
      }
      feedback("布局 · " + sizes);
      return;
    }
    const int size = std::atoi(value.c_str());
    if (size < 24 || size > 2000 ||
        !adjust_layout_region(region, size)) {
      feedback("布局无效: " + region + " " + value);
      return;
    }
    record_event("desktop.layout", region + "=" + value);
    feedback("布局已调整: " + region + "=" + value);
  } else if (command == "board") {
    std::string region = bracket_attr;
    std::string rest;
    std::getline(input, rest);
    rest = trimmed(rest);
    if (region.empty()) {
      std::istringstream tokens(rest);
      tokens >> region;
      region = lowered(trimmed(region));
      std::string remainder;
      std::getline(tokens, remainder);
      rest = trimmed(remainder);
    } else {
      region = lowered(trimmed(region));
    }
    if (region.empty()) {
      feedback("用法: board[<区域>] width <0|±像素[px]>");
      return;
    }
    const int index = board_region_index(region);
    if (index < 0) {
      feedback("区域无效: " + region);
      return;
    }
    std::string action;
    std::string value;
    {
      std::istringstream tokens(rest);
      tokens >> action;
      action = lowered(trimmed(action));
      tokens >> value;
      value = trimmed(value);
    }
    const bool horizontal = board_region_horizontal(index);
    if (action.empty()) {
      const int size = horizontal ? layout_[index].w : layout_[index].h;
      feedback("board " + region + " " +
               (horizontal ? "width" : "height") + "=" +
               std::to_string(size));
      return;
    }
    const bool want_width = action == "width" || action == "wight";
    const bool want_height = action == "height" || action == "hight";
    if (!want_width && !want_height) {
      feedback("动作: width|wight|height|hight");
      return;
    }
    if (index != kCentralIndex && want_width != horizontal) {
      feedback("区域 " + region + " 只支持 " +
               (horizontal ? "width" : "height"));
      return;
    }
    if (value.empty()) {
      const int size = want_width ? layout_[index].w : layout_[index].h;
      feedback("board " + region + " " +
               (want_width ? "width" : "height") + "=" +
               std::to_string(size));
      return;
    }
    std::string raw = value;
    if (raw.size() >= 4 && raw.substr(raw.size() - 4) == "[px]") {
      raw = raw.substr(0, raw.size() - 4);
    } else if (raw.size() >= 2 && raw.substr(raw.size() - 2) == "px") {
      raw = raw.substr(0, raw.size() - 2);
    }
    if (raw.empty()) {
      feedback("数值无效: " + value);
      return;
    }
    const int delta = std::atoi(raw.c_str());
    if (raw == "0" || raw == "+0" || raw == "-0") {
      const int default_size = board_region_default_size(index);
      if (index == kCentralIndex || default_size <= 0) {
        feedback("中心区域大小由其他区域决定，请调整 left/right/top/bottom");
        return;
      }
      if (!adjust_layout_region(kEngineRegionNames[index], default_size)) {
        feedback("区域重置失败: " + region);
        return;
      }
      save_profile();
      feedback("区域已重置: " + region + "=" +
               std::to_string(default_size));
      return;
    }
    if (delta == 0) {
      feedback("增量不能为 0");
      return;
    }
    if (index == kCentralIndex) {
      if (want_width) {
        int remaining = delta;
        int right_new = layout_[kContextIndex].w - remaining;
        const int right_min = 120;
        if (right_new < right_min) {
          remaining -= (layout_[kContextIndex].w - right_min);
          right_new = right_min;
        }
        if (right_new != layout_[kContextIndex].w) {
          adjust_layout_region(kEngineRegionNames[kContextIndex], right_new);
        }
        if (remaining > 0) {
          const int left_new = layout_[kNavigationIndex].w - remaining;
          if (left_new >= 64) {
            adjust_layout_region(kEngineRegionNames[kNavigationIndex],
                                 left_new);
          }
        }
      } else {
        int remaining = delta;
        int bottom_new = layout_[kTimelineIndex].h - remaining;
        const int bottom_min = 120;
        if (bottom_new < bottom_min) {
          remaining -= (layout_[kTimelineIndex].h - bottom_min);
          bottom_new = bottom_min;
        }
        if (bottom_new != layout_[kTimelineIndex].h) {
          adjust_layout_region(kEngineRegionNames[kTimelineIndex],
                               bottom_new);
        }
        if (remaining > 0) {
          const int top_new = layout_[kHeaderIndex].h - remaining;
          if (top_new >= 12) {
            adjust_layout_region(kEngineRegionNames[kHeaderIndex], top_new);
          }
        }
      }
    } else {
      const int current = want_width ? layout_[index].w : layout_[index].h;
      int target = current + delta;
      const int min_size = 24;
      if (target < min_size) {
        target = min_size;
      }
      if (!adjust_layout_region(kEngineRegionNames[index], target)) {
        feedback("区域调整失败: " + region);
        return;
      }
    }
    save_profile();
    const int new_size = want_width ? layout_[index].w : layout_[index].h;
    feedback("区域已调整: " + region + " " +
             (want_width ? "width" : "height") + "=" +
             std::to_string(new_size));
  } else if (command == "central") {
    std::string mode;
    input >> mode;
    mode = lowered(trimmed(mode));
    if (mode != "full" && mode != "half") {
      feedback("用法: central full|half（中央区占满或留半）");
      return;
    }
    central_span_ = mode;
    save_profile();
    sync_layout_children();
    sync_embedded_applications();
    refresh_central_panel();
    record_event("desktop.central", "span=" + mode);
    feedback(mode == "full" ? "中央区域已设为占满" : "中央区域已设为一半");
  } else if (command == "dock") {
    std::string where;
    input >> where;
    where = lowered(trimmed(where));
    int host = -1;
    if (where == "left") {
      host = kNavigationIndex;
    } else if (where == "right") {
      host = kContextIndex;
    } else if (where == "center" || where == "middle") {
      host = kCentralIndex;
    }
    if (host < 0) {
      feedback("用法: dock left|center|right（嵌入窗口位置）");
      return;
    }
    dock_host_ = host;
    save_profile();
    sync_layout_children();
    sync_embedded_applications();
    refresh_navigation_panel();
    refresh_context_panel();
    refresh_central_panel();
    record_event("desktop.dock", "dock=" + where);
    feedback("嵌入窗口已停靠: " + where);
  } else if (command == "manual") {
    std::string rest;
    std::getline(input, rest);
    rest = trimmed(rest);
    std::istringstream tokens(rest);
    std::string action;
    tokens >> action;
    action = lowered(action);
    if (action == "close" || action == "exit") {
      close_manual();
      feedback("手册已关闭");
      return;
    }
    if (action == "build") {
      std::string out_dir;
      tokens >> out_dir;
      if (out_dir.empty()) {
        out_dir = "build/manual-html";
      }
      const std::string dir = resolve_manual_dir();
      std::string error;
      if (!loom::manual::build_html(dir, out_dir, error)) {
        feedback("手册生成失败: " + error);
        return;
      }
      feedback("HTML 手册已生成: " + resolved_path(out_dir));
      record_event("desktop.manual", "build " + out_dir);
      return;
    }
    open_manual(rest);
    return;
  } else if (command == "font") {
    std::string value;
    input >> value;
    if (value.empty()) {
      feedback("用法: font <8-40>，当前 " + std::to_string(font_size_));
      return;
    }
    const int size = std::atoi(value.c_str());
    if (size < 8 || size > 40) {
      feedback("字号超出范围: " + value);
      return;
    }
    font_size_ = size;
    apply_font_size();
    save_profile();
    record_event("desktop.font", "font=" + std::to_string(size));
    feedback("字体大小已设置: " + std::to_string(size));
  } else if (command == "color") {
    std::string role;
    input >> role;
    role = lowered(trimmed(role));
    std::string value;
    std::getline(input, value);
    value = trimmed(value);
    if (role == "reset" || role.empty()) {
      for (int index = 0; index < 5; ++index) {
        override_active_[index] = false;
      }
      apply_color_overrides();
      save_profile();
      record_event("desktop.color", "reset");
      feedback("颜色已恢复主题默认");
      return;
    }
    const int index = color_role_index(role);
    if (index < 0) {
      feedback("颜色角色: bg grid node warn alert（或 reset）");
      return;
    }
    float color[3] = {};
    if (!parse_hex_color(value, color)) {
      feedback("颜色格式: #rrggbb，如 #3355aa");
      return;
    }
    override_active_[index] = true;
    for (int channel = 0; channel < 3; ++channel) {
      override_colors_[index][channel] = color[channel];
    }
    apply_color_overrides();
    save_profile();
    record_event("desktop.color", role + "=" + value);
    feedback("颜色已设置: " + role + "=" + value);
  } else {
    feedback("未知命令: " + command);
  }
}

namespace {

std::string panel_base_name(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

int color_role_index(const std::string& role) {
  if (role == "bg" || role == "background") {
    return 0;
  }
  if (role == "grid") {
    return 1;
  }
  if (role == "node" || role == "info") {
    return 2;
  }
  if (role == "warn" || role == "warning") {
    return 3;
  }
  if (role == "alert" || role == "error") {
    return 4;
  }
  return -1;
}

bool parse_hex_color(const std::string& text, float out[3]) {
  std::string hex = trimmed(text);
  if (hex.size() == 7 && hex[0] == '#') {
    hex = hex.substr(1);
  }
  if (hex.size() != 6) {
    return false;
  }
  for (char character : hex) {
    if (std::isxdigit(static_cast<unsigned char>(character)) == 0) {
      return false;
    }
  }
  unsigned int red = 0;
  unsigned int green = 0;
  unsigned int blue = 0;
  if (std::sscanf(hex.c_str(), "%2x%2x%2x", &red, &green, &blue) != 3) {
    return false;
  }
  out[0] = static_cast<float>(red) / 255.0f;
  out[1] = static_cast<float>(green) / 255.0f;
  out[2] = static_cast<float>(blue) / 255.0f;
  return true;
}

std::string clock_text() {
  const std::time_t now = std::time(nullptr);
  std::tm tm{};
  localtime_r(&now, &tm);
  char buffer[16];
  std::snprintf(buffer, sizeof(buffer), "%02d:%02d:%02d", tm.tm_hour,
                tm.tm_min, tm.tm_sec);
  return std::string(buffer);
}

}  // namespace

void LoomDesktop::install_shortcut_grabs() {
  using loom::interaction::Operation;
  shortcuts_ = std::make_unique<loom::interaction::ShortcutRegistry>();
  auto make = [](const std::string& type) {
    Operation op;
    op.operation_id = "desktop-" + type;
    op.type = type;
    op.permission_scope =
        loom::interaction::PermissionScope::LocalReversible;
    return op;
  };
  std::vector<loom::interaction::ShortcutEntry> entries = {
      {"F1", make("command_mode")}, {"F2", make("next_object")},
      {"F3", make("toggle_replay")}, {"F4", make("refresh")},
      {"F8", make("close_app")}};
  shortcuts_->add_profile("desktop", entries);

  Display* dpy = display_.display();
  Window root = DefaultRootWindow(dpy);
  const KeySym syms[] = {XK_F1, XK_F2, XK_F3, XK_F4, XK_F8};
  for (KeySym sym : syms) {
    const KeyCode code = XKeysymToKeycode(dpy, sym);
    if (code != 0) {
      XGrabKey(dpy, code, AnyModifier, root, False, GrabModeAsync,
               GrabModeAsync);
    }
  }
  XSync(dpy, False);
}

void LoomDesktop::rescan_workspace() {
  if (object_store_ == nullptr || workspace_root_.empty()) {
    return;
  }
  loom::object::ScanOptions options;
  options.max_entries = 4000;
  loom::object::Scanner scanner(options);
  const loom::object::ScanReport report = scanner.scan(workspace_root_, "fs:");
  std::vector<loom::object::Object> scanned = report.objects;
  std::vector<loom::object::ScanError> errors = report.errors;
  std::vector<std::string> notes = report.notes;
  object_store_->apply_objects(scanned, errors, notes);
  if (logger_) {
    logger_->info("rescan " + workspace_root_ + ": objects=" +
                  std::to_string(scanned.size()));
  }
  selected_object_id_.clear();
  refresh_navigation_panel();
  refresh_context_panel();
  refresh_central_panel();
  refresh_timeline_panel(true);
  update_header_hud();
}

int LoomDesktop::selected_object_index() const {
  for (std::size_t index = 0; index < objects_.size(); ++index) {
    if (objects_[index].object_id == selected_object_id_) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

void LoomDesktop::select_relative_object(int delta) {
  if (objects_.empty()) {
    return;
  }
  int current = selected_object_index();
  if (current < 0) {
    current = delta > 0 ? -1 : 0;
  }
  const int next =
      (current + delta + static_cast<int>(objects_.size())) %
      static_cast<int>(objects_.size());
  selected_object_id_ = objects_[next].object_id;
  refresh_navigation_panel();
  refresh_context_panel();
  refresh_central_panel();
}

void LoomDesktop::refresh_navigation_panel() {
  if (spatial_panels_.size() <= kNavigationIndex) {
    return;
  }
  SpatialPanelState& panel = spatial_panels_[kNavigationIndex];
  if (!panel.enabled || panel.renderer == nullptr) {
    return;
  }
  objects_ = object_store_ != nullptr ? object_store_->load_all()
                                     : std::vector<loom::object::Object>{};
  tasks_ = task_store_ != nullptr ? task_store_->load_all()
                                 : std::vector<loom::task::Task>{};
  if (selected_object_id_.empty() || selected_object_index() < 0) {
    selected_object_id_ = objects_.empty() ? std::string()
                                           : objects_.front().object_id;
  }
  panel.scene.clear();
  const std::size_t count =
      std::min(objects_.size(), kMaxPanelObjects);
  for (std::size_t index = 0; index < count; ++index) {
    const loom::object::Object& object = objects_[index];
    const int type = loom::object::type_id(object.type);
    const double x = object.spatial_initialized
                         ? object.position[0]
                         : ((index % 2 == 0) ? -0.45 : 0.45);
    const double y = object.spatial_initialized
                         ? object.position[1]
                         : 2.0 - static_cast<double>(index) * 0.42;
    const double z = object.spatial_initialized
                         ? object.position[2]
                         : (static_cast<double>(type % 3) - 1.0) * 0.7;
    panel.scene.add_node(make_spatial_node(object.object_id, type % 3, x, y, z,
                                           0.42, 0.42, 0.42));
    if (index > 0) {
      panel.scene.set_connection(objects_[index - 1].object_id,
                                 object.object_id);
    }
  }
  if (!selected_object_id_.empty()) {
    panel.scene.select_node_by_id(selected_object_id_, true);
  }
  const int selected_index = selected_object_index();
  const std::string selected =
      selected_index >= 0 ? panel_base_name(objects_[selected_index].path)
                          : std::string();
  char text[80];
  std::snprintf(text, sizeof(text), "导航 · 对象 %zu/%zu %s", count,
                objects_.size(), selected.c_str());
  std::vector<uint8_t> rgba;
  int width = 0;
  int height = 0;
  if (make_label_texture(text, rgba, width, height)) {
    panel.renderer->set_hud_texture(rgba.data(), width, height);
  }
}

void LoomDesktop::refresh_context_panel() {
  if (spatial_panels_.size() <= kContextIndex) {
    return;
  }
  SpatialPanelState& panel = spatial_panels_[kContextIndex];
  if (!panel.enabled || panel.renderer == nullptr) {
    return;
  }
  std::string text;
  const int selected_index = selected_object_index();
  if (selected_index < 0) {
    text = "上下文 · F2 选择对象";
  } else {
    const loom::object::Object& object = objects_[selected_index];
    char line[96];
    std::snprintf(line, sizeof(line), "%s · %s · %lldB",
                  loom::object::to_string(object.type),
                  panel_base_name(object.path).c_str(),
                  static_cast<long long>(object.size));
    text = line;
  }
  panel.scene.clear();
  if (selected_index >= 0) {
    const std::string selected_id = objects_[selected_index].object_id;
    panel.scene.add_node(make_spatial_node(selected_id, 1, 0.0, 0.0, 0.0,
                                           0.9, 0.9, 0.9));
    std::vector<std::string> related;
    if (object_store_ != nullptr) {
      for (const auto& relation : object_store_->relations_of(selected_id)) {
        const std::string other =
            relation.from_object_id == selected_id ? relation.to_object_id
                                                   : relation.from_object_id;
        if (std::find(related.begin(), related.end(), other) == related.end()) {
          related.push_back(other);
        }
      }
    }
    const std::string source = objects_[selected_index].source;
    for (std::size_t index = 0;
         index < objects_.size() && related.size() < 8; ++index) {
      if (static_cast<int>(index) == selected_index ||
          objects_[index].source != source) {
        continue;
      }
      if (std::find(related.begin(), related.end(), objects_[index].object_id) ==
          related.end()) {
        related.push_back(objects_[index].object_id);
      }
    }
    int ring = 0;
    for (const std::string& id : related) {
      const loom::object::Object* object = nullptr;
      for (const auto& candidate : objects_) {
        if (candidate.object_id == id) {
          object = &candidate;
          break;
        }
      }
      if (object == nullptr) continue;
      const double angle = ring * 2.399963;
      panel.scene.add_node(make_spatial_node(
          id, loom::object::type_id(object->type) % 3,
          0.9 * std::cos(angle), 0.2 * std::sin(angle * 0.7),
          0.9 * std::sin(angle), 0.4, 0.4, 0.4));
      panel.scene.set_connection(selected_id, id);
      ++ring;
    }
    panel.scene.select_node_by_id(selected_id, true);
  }
  std::vector<uint8_t> rgba;
  int width = 0;
  int height = 0;
  if (make_label_texture(text, rgba, width, height)) {
    panel.renderer->set_hud_texture(rgba.data(), width, height);
  }
}

void LoomDesktop::update_central_command_hud() {
  if (spatial_panels_.size() <= kCentralIndex) {
    return;
  }
  SpatialPanelState& panel = spatial_panels_[kCentralIndex];
  if (!panel.enabled || panel.renderer == nullptr) {
    return;
  }

  std::vector<std::string> lines;
  if (manual_open_) {
    lines.push_back("手册 · " + manual_title_);
    lines.push_back("");
    std::istringstream stream(manual_text_);
    std::string line;
    while (std::getline(stream, line)) {
      lines.push_back(line);
    }
  } else if (help_open_) {
    std::istringstream stream(help_text(help_topic_));
    std::string line;
    while (std::getline(stream, line)) {
      lines.push_back(line);
    }
  } else if (command_mode_) {
    lines.push_back("> " + command_buffer_ + "_");
    if (!completion_candidates_.empty()) {
      std::string candidates;
      for (std::size_t index = 0; index < completion_candidates_.size();
           ++index) {
        if (index != 0) {
          candidates += "  ";
        }
        if (index == completion_index_) {
          candidates += "»" + completion_candidates_[index] + "«";
        } else {
          candidates += completion_candidates_[index];
        }
      }
      lines.push_back("补全: " + candidates);
    }
    lines.push_back("Tab 补全 · Enter 执行 · Esc 取消");
  } else if (std::chrono::steady_clock::now() < header_message_until_ &&
             !header_message_.empty()) {
    std::istringstream stream(header_message_);
    std::string line;
    while (std::getline(stream, line)) {
      lines.push_back(line);
    }
  } else {
    return;
  }

  const int panel_w = layout_[kCentralIndex].w > 0
                          ? layout_[kCentralIndex].w
                          : 584;
  const int panel_h = layout_[kCentralIndex].h > 0
                          ? layout_[kCentralIndex].h
                          : 538;
  const int max_text_w = std::max(200, panel_w - 24);
  const int footer_h = font_size_ + 8;
  const int max_text_h = std::max(120, panel_h - footer_h - 16);

  std::vector<int> line_heights;
  int measured_w = 0;
  int measured_h = 0;
  if (!measure_text_block(lines, max_text_w, line_heights, measured_w,
                          measured_h)) {
    return;
  }
  const auto pages = paginate_text_lines(line_heights, max_text_h);
  hud_page_count_ = static_cast<int>(pages.size());
  if (hud_page_ < 0) {
    hud_page_ = 0;
  }
  if (hud_page_ >= hud_page_count_) {
    hud_page_ = hud_page_count_ - 1;
  }
  const auto& page = pages[static_cast<std::size_t>(hud_page_)];
  std::vector<std::string> page_lines(
      lines.begin() + static_cast<std::ptrdiff_t>(page.first),
      lines.begin() + static_cast<std::ptrdiff_t>(page.second));
  if (hud_page_count_ > 1) {
    page_lines.push_back("— 第 " + std::to_string(hud_page_ + 1) + "/" +
                         std::to_string(hud_page_count_) +
                         " 页 · PageUp/PageDown —");
  }
  hud_text_font_size_ = font_size_;

  // The detailed command output replaces the 3D scene while it is active.
  panel.scene.clear();
  std::vector<uint8_t> rgba;
  int width = 0;
  int height = 0;
  if (make_text_block_texture(page_lines, rgba, width, height, max_text_w)) {
    panel.renderer->set_hud_texture(rgba.data(), width, height);
  }
}

void LoomDesktop::change_hud_page(int delta) {
  if (hud_page_count_ <= 1) {
    return;
  }
  int page = hud_page_ + delta;
  page = std::max(0, std::min(hud_page_count_ - 1, page));
  if (page == hud_page_) {
    return;
  }
  hud_page_ = page;
  if (!header_message_.empty()) {
    header_message_until_ = std::chrono::steady_clock::now() +
                            std::chrono::seconds(6);
  }
  refresh_central_panel();
}

void LoomDesktop::refresh_central_panel() {
  if (spatial_panels_.size() <= kCentralIndex) {
    return;
  }
  SpatialPanelState& panel = spatial_panels_[kCentralIndex];
  if (!panel.enabled || panel.renderer == nullptr) {
    return;
  }
  // Command mode / help / feedback: the detailed output is shown in the
  // central area instead of the 3D scene.
  if (command_mode_ || help_open_ || manual_open_ ||
      (std::chrono::steady_clock::now() < header_message_until_ &&
       !header_message_.empty())) {
    update_central_command_hud();
    return;
  }
  panel.scene.clear();
  panel.scene.add_node(
      make_spatial_node("app", 0, 0.0, 0.45, -1.2, 1.5, 0.9, 0.5));
  const std::size_t count =
      std::min(objects_.size(), static_cast<std::size_t>(8));
  for (std::size_t index = 0; index < count; ++index) {
    const loom::object::Object& object = objects_[index];
    const double angle = static_cast<double>(index) * 2.399963;
    const int color =
        static_cast<int>(loom::object::type_id(object.type) % 3);
    const double x = object.spatial_initialized ? object.position[0]
                                                : 2.4 * std::cos(angle);
    const double y = object.spatial_initialized
                         ? object.position[1]
                         : 0.35 + 0.25 * std::sin(angle * 0.5);
    const double z = object.spatial_initialized
                         ? object.position[2]
                         : 2.4 * std::sin(angle) - 0.4;
    panel.scene.add_node(make_spatial_node(object.object_id, color, x, y, z,
                                           0.55, 0.55, 0.55));
    panel.scene.set_connection("app", object.object_id);
  }
  if (!selected_object_id_.empty()) {
    panel.scene.select_node_by_id(selected_object_id_, true);
  }
  const int selected_index = selected_object_index();
  const std::string selected =
      selected_index >= 0 ? panel_base_name(objects_[selected_index].path)
                          : std::string();
  char text[80];
  const std::string app_name =
      central_app_.empty() ? std::string("无嵌入") : central_app_;
  std::snprintf(text, sizeof(text), "应用工作区 · %s · %s", app_name.c_str(),
                selected.c_str());
  std::vector<uint8_t> rgba;
  int width = 0;
  int height = 0;
  if (make_label_texture(text, rgba, width, height)) {
    panel.renderer->set_hud_texture(rgba.data(), width, height);
  }
}

void LoomDesktop::update_header_hud() {
  if (spatial_panels_.size() <= kHeaderIndex) {
    return;
  }
  SpatialPanelState& panel = spatial_panels_[kHeaderIndex];
  if (!panel.enabled || panel.renderer == nullptr) {
    return;
  }
  std::string text;
  if (manual_open_) {
    text = "手册 · " + manual_title_ + " · Esc 关闭";
  } else if (help_open_) {
    // The detailed help is rendered in the central area; the header keeps a
    // short breadcrumb so the user knows which topic is open.
    text = "帮助 · " + (help_topic_.empty() ? std::string("总览") : help_topic_);
  } else if (command_mode_) {
    // The detailed command output (completion, hints) is rendered in the
    // central area; the header keeps the live prompt.
    text = "> " + command_buffer_ + "_";
  } else if (std::chrono::steady_clock::now() < header_message_until_ &&
             !header_message_.empty()) {
    // Multi-line feedback (e.g. env listings) is rendered in the central
    // area; the header keeps only the first line as a breadcrumb.
    text = header_message_.substr(0, header_message_.find('\n'));
  } else {
    char line[128];
    std::snprintf(line, sizeof(line),
                  "状态 · %s · 对象 %zu · 任务 %zu · F1 命令",
                  clock_text().c_str(), objects_.size(), tasks_.size());
    text = line;
  }
  std::vector<uint8_t> rgba;
  int width = 0;
  int height = 0;
  if (make_label_texture(text, rgba, width, height)) {
    panel.renderer->set_hud_texture(rgba.data(), width, height);
  }
}

void LoomDesktop::handle_desktop_key(XEvent& event) {
  if (event.type != KeyPress || shortcuts_ == nullptr) {
    return;
  }
  if (command_mode_) {
    KeySym keysym = XLookupKeysym(const_cast<XKeyEvent*>(&event.xkey), 0);
    if (keysym == XK_Escape) {
      leave_command_mode();
      return;
    }
    if (keysym == XK_Return || keysym == XK_KP_Enter) {
      const std::string line = command_buffer_;
      if (!line.empty()) {
        command_history_.push_back(line);
        if (command_history_.size() > 200) {
          command_history_.erase(command_history_.begin());
        }
        save_profile();
      }
      history_cursor_ = -1;
      history_draft_.clear();
      completion_candidates_.clear();
      leave_command_mode();
      exec_command(line);
      return;
    }
    if (keysym == XK_BackSpace) {
      if (!command_buffer_.empty()) {
        command_buffer_.pop_back();
      }
      completion_candidates_.clear();
      update_command_hud();
      return;
    }
    if (keysym == XK_Tab) {
      if (completion_candidates_.empty()) {
        apply_completion(command_buffer_);
      } else if (completion_candidates_.size() > 1) {
        // Cycle through candidates on repeated Tab.
        completion_index_ =
            (completion_index_ + 1) % completion_candidates_.size();
        std::vector<std::string> words = split_words(completion_base_);
        const bool trailing_space =
            !completion_base_.empty() &&
            std::isspace(static_cast<unsigned char>(completion_base_.back()));
        if (!trailing_space && !words.empty()) {
          words.pop_back();
        }
        std::string rebuilt;
        for (const std::string& word : words) {
          rebuilt += word;
          rebuilt += ' ';
        }
        rebuilt += completion_candidates_[completion_index_];
        command_buffer_ = rebuilt;
        show_completion_candidates();
      }
      update_command_hud();
      return;
    }
    if (keysym == XK_Up || keysym == XK_Down) {
      if (command_history_.empty()) {
        return;
      }
      if (keysym == XK_Up) {
        if (history_cursor_ < 0) {
          history_draft_ = command_buffer_;
          history_cursor_ = static_cast<int>(command_history_.size()) - 1;
        } else if (history_cursor_ > 0) {
          --history_cursor_;
        }
      } else {
        if (history_cursor_ >= 0) {
          ++history_cursor_;
          if (history_cursor_ >= static_cast<int>(command_history_.size())) {
            history_cursor_ = -1;
            command_buffer_ = history_draft_;
            update_command_hud();
            return;
          }
        }
      }
      if (history_cursor_ >= 0 &&
          history_cursor_ < static_cast<int>(command_history_.size())) {
        command_buffer_ = command_history_[history_cursor_];
      }
      completion_candidates_.clear();
      update_command_hud();
      return;
    }
    char buffer[8] = {};
    XLookupString(const_cast<XKeyEvent*>(&event.xkey), buffer, sizeof(buffer),
                  nullptr, nullptr);
    if (buffer[0] == '?') {
      // `?` is a help trigger when it starts the line or follows a space;
      // otherwise it is inserted as ordinary text (e.g. a search pattern).
      const bool trigger =
          command_buffer_.empty() ||
          std::isspace(static_cast<unsigned char>(command_buffer_.back()));
      if (trigger) {
        std::vector<std::string> words = split_words(command_buffer_);
        std::string topic;
        if (!words.empty()) {
          topic = words.front();
          if (words.size() > 1) {
            topic += ' ' + words.back();
          }
        }
        leave_command_mode();
        open_help(topic);
        return;
      }
    }
    if (buffer[0] >= 0x20 && buffer[0] < 0x7f) {
      command_buffer_.push_back(buffer[0]);
      completion_candidates_.clear();
    }
    update_command_hud();
    return;
  }
  if (manual_open_) {
    const KeySym manual_keysym =
        XLookupKeysym(const_cast<XKeyEvent*>(&event.xkey), 0);
    if (manual_keysym == XK_Page_Up || manual_keysym == XK_KP_Page_Up) {
      change_hud_page(-1);
      return;
    }
    if (manual_keysym == XK_Page_Down || manual_keysym == XK_KP_Page_Down) {
      change_hud_page(1);
      return;
    }
    if (manual_keysym == XK_Escape) {
      close_manual();
      return;
    }
  }
  if (help_open_) {
    const KeySym help_keysym =
        XLookupKeysym(const_cast<XKeyEvent*>(&event.xkey), 0);
    if (help_keysym == XK_Page_Up || help_keysym == XK_KP_Page_Up) {
      change_hud_page(-1);
      return;
    }
    if (help_keysym == XK_Page_Down || help_keysym == XK_KP_Page_Down) {
      change_hud_page(1);
      return;
    }
    if (help_keysym == XK_Escape || help_keysym == XK_Return ||
        help_keysym == XK_KP_Enter) {
      close_help();
      return;
    }
  }
  const KeySym feedback_keysym =
      XLookupKeysym(const_cast<XKeyEvent*>(&event.xkey), 0);
  if (std::chrono::steady_clock::now() < header_message_until_ &&
      !header_message_.empty()) {
    if (feedback_keysym == XK_Page_Up || feedback_keysym == XK_KP_Page_Up ||
        feedback_keysym == XK_Up) {
      change_hud_page(-1);
      return;
    }
    if (feedback_keysym == XK_Page_Down || feedback_keysym == XK_KP_Page_Down ||
        feedback_keysym == XK_Down) {
      change_hud_page(1);
      return;
    }
  }
  const char* name =
      XKeysymToString(XLookupKeysym(const_cast<XKeyEvent*>(&event.xkey), 0));
  if (name == nullptr) {
    return;
  }
  const auto operation = shortcuts_->resolve("desktop", name);
  if (!operation.has_value()) {
    return;
  }
  if (logger_) {
    logger_->info(std::string("shortcut ") + name + " -> " + operation->type);
  }
  if (operations_ == nullptr) {
    return;
  }
  loom::interaction::Operation shortcut = *operation;
  shortcut.origin = loom::interaction::OperationOrigin::Shortcut;
  shortcut.operation_id = "shortcut-" + std::string(name) + "-" +
                          std::to_string(++event_counter_);
  shortcut.idempotency_key = shortcut.operation_id;
  operations_->execute(shortcut);
}

void LoomDesktop::sync_spatial_panels() {
  Display* dpy = display_.display();
  for (auto& panel : spatial_panels_) {
    if (!panel.enabled || panel.renderer == nullptr) {
      continue;
    }
    const LayoutContainer& container = layout_[panel.region_index];
    const graphics::RegionRect* rect =
        layout_engine_.find(kEngineRegionNames[panel.region_index]);
    if (container.window == None || rect == nullptr || !rect->visible ||
        rect->collapsed || rect->w <= 2 || rect->h <= 2) {
      XWindowAttributes attrs;
      if (XGetWindowAttributes(dpy, panel.renderer->window(), &attrs) != 0 &&
          attrs.map_state != IsUnmapped) {
        XUnmapWindow(dpy, panel.renderer->window());
      }
      continue;
    }
    const int width = std::max(1, rect->w - 2);
    const int height = std::max(1, rect->h - 2);
    XWindowAttributes attrs;
    if (XGetWindowAttributes(dpy, panel.renderer->window(), &attrs) == 0) {
      continue;
    }
    if (attrs.width != width || attrs.height != height) {
      XResizeWindow(dpy, panel.renderer->window(),
                    static_cast<unsigned int>(width),
                    static_cast<unsigned int>(height));
    }
    if (attrs.map_state == IsUnmapped) {
      XMapWindow(dpy, panel.renderer->window());
    }
    panel.renderer->resize(width, height);
  }
  XSync(dpy, False);
  // The timeline surface is resolution-dependent; rebuild it after resizes.
  refresh_timeline_panel(true);
}

void LoomDesktop::destroy_spatial_panels() {
  for (auto& panel : spatial_panels_) {
    if (panel.renderer != nullptr) {
      panel.renderer->release();
    }
    panel.enabled = false;
  }
  spatial_panels_.clear();
  spatial_enabled_ = false;
}

int LoomDesktop::render_spatial_panels() {
  if (!spatial_enabled_ || spatial_panels_.empty()) {
    return 0;
  }
  // Region content (objects/tasks/clock) refreshes at 1 Hz.
  const auto overview_now = std::chrono::steady_clock::now();
  if (std::chrono::duration_cast<std::chrono::milliseconds>(
          overview_now - last_overview_refresh_)
          .count() >= 1000) {
    last_overview_refresh_ = overview_now;
    refresh_navigation_panel();
    refresh_context_panel();
    refresh_central_panel();
    update_header_hud();
  }
  const auto now = std::chrono::steady_clock::now();
  const double elapsed =
      std::chrono::duration<double>(now - spatial_start_time_).count();
  // ADR-0008: replay cursor advances every frame; scene rebuild is throttled
  // inside refresh_timeline_panel().
  if (timeline_.initialized && timeline_.replay &&
      spatial_panels_.size() > kTimelineIndex &&
      spatial_panels_[kTimelineIndex].enabled) {
    const double delta = std::max(0.0, elapsed - last_timeline_elapsed_);
    timeline_.replay_cursor_ms +=
        delta * (static_cast<double>(timeline_.window_ms) / 20000.0);
    const int64_t view_right =
        timeline_.center_ms + timeline_.window_ms / 2;
    if (timeline_.replay_cursor_ms >= static_cast<double>(view_right)) {
      timeline_.replay_cursor_ms = static_cast<double>(view_right);
    }
  }
  last_timeline_elapsed_ = elapsed;
  refresh_timeline_panel(false);
  int64_t total_us = 0;
  auto last_log = now;
  for (size_t index = 0; index < spatial_panels_.size(); ++index) {
    SpatialPanelState& panel = spatial_panels_[index];
    if (!panel.enabled || panel.renderer == nullptr) {
      continue;
    }
    update_panel_scene(static_cast<int>(index), elapsed);
    const auto begin = std::chrono::steady_clock::now();
    const bool ok = panel.renderer->render_frame(panel.camera, panel.scene);
    total_us += std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - begin)
                    .count();
    if (!ok && logger_ &&
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - last_log)
                .count() >= 2000) {
      last_log = std::chrono::steady_clock::now();
      logger_->warn("spatial panel render failed: " +
                    panel.renderer->context().last_init_error());
    }
  }
  return static_cast<int>(total_us);
}

void LoomDesktop::sync_embedded_applications() {
  Display* dpy = display_.display();
  if (dock_host_ < 0 || dock_host_ >= 5 ||
      layout_[dock_host_].window == None) {
    return;
  }
  // LayoutEngine::find may return nullptr when the engine has no rectangle
  // for the name (e.g. an unexpected/empty layout state); guard the
  // dereference (P0-D refactor must not dereference a possibly-null find
  // result) before using the central region geometry.
  const graphics::RegionRect* rect =
      layout_engine_.find(kEngineRegionNames[dock_host_]);
  if (rect == nullptr) {
    return;
  }
  const graphics::RegionRect& rect_ref = *rect;
  if (rect_ref.w <= 0 || rect_ref.h <= 0) {
    return;
  }

  // The central region geometry changed: resize the central host container
  // to the new rect (X11 resource safety: only configure, never destroy) and
  // keep any embedded target window sized to the host.
  LayoutContainer& central = layout_[dock_host_];
  const bool central_geometry_changed =
      central.w != rect_ref.w || central.h != rect_ref.h ||
      central.x != rect_ref.x || central.y != rect_ref.y;
  if (central_geometry_changed) {
    XWindowChanges changes;
    changes.width = static_cast<int>(rect_ref.w);
    changes.height = static_cast<int>(rect_ref.h);
    if (XConfigureWindow(dpy, central.window, CWWidth | CWHeight, &changes) ==
        0) {
      if (logger_) {
        logger_->warn(std::string("central host resize failed: ") +
                      kLayoutNames[kCentralIndex]);
      }
    }
    if (XMoveWindow(dpy, central.window, static_cast<int>(rect_ref.x),
                    static_cast<int>(rect_ref.y)) == 0) {
      if (logger_) {
        logger_->warn(std::string("central host move failed: ") +
                      kLayoutNames[kCentralIndex]);
      }
    }
    central.x = rect_ref.x;
    central.y = rect_ref.y;
    central.w = rect_ref.w;
    central.h = rect_ref.h;
  }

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
      bool in_any_host = false;
      for (int host_index : {kNavigationIndex, kCentralIndex, kContextIndex}) {
        if (host_index >= 0 && host_index < 5 &&
            layout_[host_index].window != None &&
            child_parent == layout_[host_index].window) {
          in_any_host = true;
          break;
        }
      }
      if (children != nullptr) {
        XFree(children);
      }
      if (!in_any_host) {
        // Find the pid for this target before removing it from tracking so we
        // can tell a single window closing from the whole process exiting.
        pid_t target_pid = 0;
        for (const auto& entry : embedded_pids_) {
          if (entry.first == target) {
            target_pid = entry.second;
            break;
          }
        }
        // Application exited abnormally or its window was replaced: detach the
        // target back to the root so no stale child / owned id remains under
        // the central container (P0-C requirement 10).
        loom::x11::ReparentEngine reparent(display_);
        reparent.detach_to_root(target);
        const std::size_t idx =
            std::find(embedded_targets_.begin(), embedded_targets_.end(),
                      target) - embedded_targets_.begin();
        if (idx != embedded_targets_.size()) {
          embedded_targets_.erase(embedded_targets_.begin() + idx,
                                  embedded_targets_.begin() + idx + 1);
        }
        for (std::size_t pid_index = 0;
             pid_index < embedded_pids_.size();) {
          if (embedded_pids_[pid_index].first == target) {
            embedded_pids_.erase(embedded_pids_.begin() + pid_index);
          } else {
            ++pid_index;
          }
        }
        // P8.2: distinguish a single window closing from the whole process
        // exiting. A window close ends only that window's interval; a process
        // exit ends every interval still open for the pid.
          const int64_t end_ms =
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::system_clock::now().time_since_epoch())
                  .count();
        const bool process_alive = process_is_alive(target_pid);
        for (AppRun& run : app_runs_) {
          if (run.end_ms != 0) {
            continue;
          }
          if (run.window_id == target) {
            run.end_ms = end_ms;
            run.status = process_alive ? "Exited" : "Crashed";
            run.exit_reason = process_alive ? "window closed" : "process gone";
            record_event("app.lifecycle",
                         "end activity_id=" + run.activity_id +
                             " app=" + run.label +
                             " pid=" + std::to_string(run.pid) +
                             " window=" + std::to_string(run.window_id) +
                             " end_ms=" + std::to_string(end_ms) +
                             " status=" + run.status +
                             " reason=" + run.exit_reason);
          } else if (!process_alive && target_pid > 0 &&
                     run.pid == target_pid) {
            run.end_ms = end_ms;
            run.status = "Crashed";
            run.exit_reason = "process gone";
            record_event("app.lifecycle",
                         "end activity_id=" + run.activity_id +
                             " app=" + run.label +
                             " pid=" + std::to_string(run.pid) +
                             " end_ms=" + std::to_string(end_ms) +
                             " status=Crashed reason=process-gone");
          }
        }
        if (!process_alive && embedded_targets_.empty()) {
          // The embedded application process is gone; forget it so the next
          // session does not try to restore a dead program.
          central_app_.clear();
          record_event("desktop.app", "exit");
          save_profile();
          refresh_central_panel();
        } else if (embedded_targets_.empty()) {
          // A window closed but the process is still alive: keep central_app_
          // so the desktop can restore it, and keep the activity open.
          save_profile();
        }
        continue;
      }
      loom::x11::ReparentEngine reparent(display_);
      int app_x = 0;
      int app_y = 0;
      int app_w = 0;
      int app_h = 0;
      application_rect(app_x, app_y, app_w, app_h);
      if (!reparent.attach(central.window, target, app_x, app_y,
                           static_cast<unsigned int>(app_w),
                           static_cast<unsigned int>(app_h))) {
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
                  rect_ref.w, rect_ref.h, rect_ref.x, rect_ref.y);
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
                       &changes) == 0) {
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
  embed_application("xterm");
}

void LoomDesktop::embed_central_application() {
  if (central_app_.empty()) {
    return;
  }
  embed_application(central_app_);
}

void LoomDesktop::close_embedded_applications() {
  close_embedded_applications_matching(nullptr);
}

bool LoomDesktop::close_embedded_application(
    const std::string& application_id) {
  return close_embedded_applications_matching(&application_id);
}

bool LoomDesktop::close_embedded_applications_matching(
    const std::string* application_id) {
  Display* dpy = display_.display();
  std::vector<std::pair<uint64_t, pid_t>> targets;
  if (application_id == nullptr) {
    targets = embedded_pids_;
  } else {
    for (const auto& run : app_runs_) {
      if (run.label == *application_id && run.end_ms == 0) {
        targets.emplace_back(run.window_id, run.pid);
      }
    }
    if (targets.empty() && application_registry_ != nullptr) {
      loom::integration::ApplicationRecord record;
      if (application_registry_->get(*application_id, record) &&
          record.window_id != 0) {
        for (const auto& entry : embedded_pids_) {
          if (entry.first == record.window_id) {
            targets.push_back(entry);
          }
        }
      }
    }
  }
  if (targets.empty()) {
    return false;
  }
  std::vector<pid_t> signalled;
  for (const auto& [target, pid] : targets) {
    if (pid > 0 && ::kill(pid, 0) == 0) {
      ::kill(pid, SIGTERM);
      signalled.push_back(pid);
    }
    // Hide the window immediately; its DestroyNotify removes it from the
    // container once the process is gone.
    if (target != None) {
      XUnmapWindow(dpy, target);
    }
  }
  if (!signalled.empty()) {
    // Brief grace period, then force anything that ignored SIGTERM (for
    // example a vim session with unsaved changes).
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    for (pid_t pid : signalled) {
      if (::kill(pid, 0) == 0) {
        ::kill(pid, SIGKILL);
      }
    }
  }
  if (!app_runs_.empty()) {
    const int64_t end_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count();
    bool closed_run = false;
    for (AppRun& run : app_runs_) {
      if (run.end_ms == 0) {
        if (application_id != nullptr && run.label != *application_id) {
          continue;
        }
        run.end_ms = end_ms;
        run.status = "Exited";
        run.exit_reason = "user close";
        closed_run = true;
        record_event("app.lifecycle",
                     "end activity_id=" + run.activity_id +
                         " app=" + run.label +
                         " pid=" + std::to_string(run.pid) +
                         " end_ms=" + std::to_string(end_ms) +
                         " status=Exited reason=user-close");
      }
    }
    if (closed_run) {
      record_event("desktop.app", "exit");
    }
    if (application_registry_ != nullptr) {
      for (const AppRun& run : app_runs_) {
        if (run.end_ms != 0 &&
            (application_id == nullptr || run.label == *application_id)) {
          application_registry_->update_state(
              run.label, loom::integration::ApplicationState::Stopped,
              "user close");
        }
      }
    }
  }
  for (const auto& [target, pid] : targets) {
    (void)pid;
    embedded_targets_.erase(
        std::remove(embedded_targets_.begin(), embedded_targets_.end(), target),
        embedded_targets_.end());
    embedded_pids_.erase(
        std::remove_if(embedded_pids_.begin(), embedded_pids_.end(),
                       [target](const auto& entry) {
                         return entry.first == target;
                       }),
        embedded_pids_.end());
  }
  if (application_host_ != nullptr) {
    if (application_id == nullptr) {
      for (const std::string& id : application_host_->applications()) {
        application_host_->remove(id);
      }
    } else {
      application_host_->remove(*application_id);
    }
  }
  if (application_id == nullptr || central_app_ == *application_id) {
    central_app_.clear();
  }
  return true;
}

void LoomDesktop::focus_embedded_application() {
  if (application_host_ != nullptr && !application_host_->active().empty()) {
    application_host_->activate(application_host_->active());
    XSync(display_.display(), False);
    return;
  }
  if (!embedded_targets_.empty()) {
    XSetInputFocus(display_.display(), embedded_targets_.back(),
                   RevertToParent, CurrentTime);
    XSync(display_.display(), False);
    std::string focused;
    for (const auto& run : app_runs_) {
      if (run.end_ms == 0 &&
          run.window_id == embedded_targets_.back()) {
        focused = run.label;
        break;
      }
    }
    if (!focused.empty()) {
      record_event("desktop.focus.changed", "app=" + focused);
    }
  }
}

void LoomDesktop::set_embedded_visible(bool visible) {
  Display* dpy = display_.display();
  for (uint64_t target : embedded_targets_) {
    if (target == None) {
      continue;
    }
    if (visible) {
      XMapWindow(dpy, target);
    } else {
      XUnmapWindow(dpy, target);
    }
  }
  XSync(dpy, False);
}

namespace {

struct AppLaunchSpec {
  const char* label;
  const char* program;
  const char* arg1;
  const char* arg2;
};

// Returns true when `name` resolves to an executable on PATH.
bool program_in_path(const char* name) {
  const char* path_env = std::getenv("PATH");
  if (path_env == nullptr || path_env[0] == '\0') {
    return false;
  }
  std::string paths(path_env);
  std::size_t start = 0;
  while (start <= paths.size()) {
    const std::size_t end = paths.find(':', start);
    const std::string dir = paths.substr(
        start, end == std::string::npos ? std::string::npos : end - start);
    if (!dir.empty()) {
      const std::string full = dir + "/" + name;
      if (access(full.c_str(), X_OK) == 0) {
        return true;
      }
    }
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  return false;
}

const AppLaunchSpec* find_app_launch(const std::string& label) {
  static const AppLaunchSpec kApps[] = {
      {"xterm", "xterm", nullptr, nullptr},
      {"terminal", "xterm", nullptr, nullptr},
      {"vim", "gvim", nullptr, nullptr},
      {"nano", "xterm", "-e", "nano"},
      {"htop", "xterm", "-e", "htop"},
      {"top", "xterm", "-e", "top"},
      {"bash", "xterm", "-e", "bash"},
      {"sh", "xterm", "-e", "sh"},
      {"emacs", "emacs", nullptr, nullptr},
      {"gimp", "gimp", nullptr, nullptr},
      {"firefox", "firefox", nullptr, nullptr},
  };
  for (const AppLaunchSpec& app : kApps) {
    if (label == app.label) {
      return &app;
    }
  }
  return nullptr;
}

// Built-in launch arguments. These are used when the user has not configured
// per-application arguments (`app args <name> ...`). Keeping them in one place
// makes the defaults discoverable and easy to override.
std::vector<std::string> default_app_args(const std::string& label) {
  if (label == "emacs") {
    // X11 emacs: skip the splash and open maximized so the embedded frame
    // fills the central viewport instead of its program-specified size.
    return {"--no-splash", "--maximize"};
  }
  if (label == "vim") {
    // Loom embeds vim as the primary editor: make `:q` leave directly
    // (the operator asked for :q to exit), while F8/close remains the
    // generic force path for any other application.
    return {"-c", "cnoreabbrev q q!"};
  }
  return {};
}

}  // namespace

// Launches an application by label (e.g. "xterm", "emacs", ...) and
// reparents its window into the central application host container. The
// launch command comes from the label itself (the application is started
// with that program name). This is event-driven instance-level management:
// no fixed delay, no first-match matching of arbitrary windows (P0-C).
// Discovery uses precise PID matching by the launched process; on failure the
// application is simply not tracked. Launched processes are always
// registered for safe teardown on exit via EmbeddingPolicy.
void LoomDesktop::embed_application(const std::string& label,
                                    const std::vector<std::string>& launch_args,
                                    const std::vector<std::pair<std::string, std::string>>*
                                        extra_env) {
  Display* dpy = display_.display();

  pid_t pid = fork();
  if (pid == 0) {
    std::string program = label;
    std::vector<std::string> extra_args;
    std::vector<std::pair<std::string, std::string>> envs;
    const LaunchBox* box = find_box(label);
    if (box != nullptr) {
      envs = box->envs;
      extra_args = box->args;
      if (!box->command.empty()) {
        program = box->command;
      }
    }
    // Per-application environment variables (app[<name>] env KEY=VALUE).
    const auto app_env_it = app_envs_.find(label);
    if (app_env_it != app_envs_.end()) {
      for (const auto& env : app_env_it->second) {
        envs.push_back(env);
      }
    }
    if (extra_env != nullptr) {
      for (const auto& env : *extra_env) {
        envs.push_back(env);
      }
    }
    if (program == label) {
      const AppLaunchSpec* spec = find_app_launch(label);
      if (spec != nullptr) {
        program = spec->program;
        if (spec->arg1 != nullptr) {
          extra_args.push_back(spec->arg1);
        }
        if (spec->arg2 != nullptr) {
          extra_args.push_back(spec->arg2);
        }
      }
      // GUI vim is preferred (no terminal in the way, so `:` and the leader
      // key reach vim directly). When gvim is not installed, fall back to the
      // terminal wrapper so the editor still opens.
      if (label == "vim" && program == "gvim" && !program_in_path("gvim")) {
        program = "xterm";
        extra_args.insert(extra_args.begin(), {"-e", "vim"});
      }
      // P8.9: user-configured arguments override the built-in defaults.
      const auto args_it = app_args_.find(label);
      if (args_it != app_args_.end()) {
        extra_args.insert(extra_args.end(), args_it->second.begin(),
                          args_it->second.end());
      } else {
        const std::vector<std::string> defaults = default_app_args(label);
        extra_args.insert(extra_args.end(), defaults.begin(), defaults.end());
      }
      // One-shot arguments from `app <name> [args...]` are appended last so
      // they can override or extend the persistent/default arguments.
      extra_args.insert(extra_args.end(), launch_args.begin(),
                        launch_args.end());
    }
    for (const auto& env : envs) {
      setenv(env.first.c_str(), env.second.c_str(), 1);
    }
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(program.c_str()));
    for (std::string& arg : extra_args) {
      argv.push_back(const_cast<char*>(arg.c_str()));
    }
    argv.push_back(nullptr);
    execvp(argv[0], argv.data());
    _exit(127);
  }
  if (logger_) {
    logger_->info("embedded application " + label + " launched (pid=" +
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
  const int embed_timeout_ms = 20000;
  const auto begin = std::chrono::steady_clock::now();
  auto pump_window_manager_requests = [&]() {
    XEvent event;
    while (XCheckTypedEvent(dpy, MapRequest, &event)) {
      handle_window_manager_event(event);
    }
    while (XCheckTypedEvent(dpy, ConfigureRequest, &event)) {
      handle_window_manager_event(event);
    }
  };
    auto find_target = [&]() -> Window {
      if (window_manager_ != nullptr) {
        for (Window client : window_manager_->registry().clients()) {
          const auto* managed = window_manager_->registry().find(client);
          XWindowAttributes attributes{};
          if (managed != nullptr && managed->pid == pid &&
              XGetWindowAttributes(dpy, client, &attributes) &&
              attributes.map_state == IsViewable) {
            return client;
          }
        }
      }
      for (const auto& info : discoverer.discover()) {
        if (info.is_viewable && !info.override_redirect &&
            info.pid == static_cast<unsigned long>(pid)) {
          return info.window;
        }
      }
      return None;
    };
    auto poll = [&]() {
      pump_window_manager_requests();
      if (target == None) {
        target = find_target();
        target_found = target != None;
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
  if (!target_found && process_alive == 0) {
    // One retry with a shorter timeout.
    target_found = false;
    target = None;
    const int retry_timeout_ms = 5000;
    const auto rbegin = std::chrono::steady_clock::now();
    auto rpoll = [&]() {
      pump_window_manager_requests();
      if (target == None) {
        target = find_target();
        target_found = target != None;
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
      if (process_alive == 0) {
        logger_->warn(label + " window not found after retry (pid=" +
                      std::to_string(pid) + "); startup failed, no embed");
      } else {
        logger_->warn(label + " process exited before window appeared (pid=" +
                      std::to_string(pid) + "); startup failed, no embed");
      }
    }
    record_event("app.lifecycle",
                 "start activity_id=act-failed-" + std::to_string(pid) +
                     " app=" + label + " pid=" + std::to_string(pid) +
                     " session=" + session_id_ + " status=Crashed reason=no-window");
    if (application_registry_ != nullptr) {
      application_registry_->update_state(
          label, loom::integration::ApplicationState::Crashed, "no-window");
    }
    return;
  }

  loom::x11::ReparentEngine reparent(display_);
  int app_x = 0;
  int app_y = 0;
  int app_w = 0;
  int app_h = 0;
  application_rect(app_x, app_y, app_w, app_h);
  bool ok = reparent.attach(layout_[dock_host_].window, target, app_x,
                            app_y, static_cast<unsigned int>(app_w),
                            static_cast<unsigned int>(app_h));
  if (!ok) {
    if (logger_) {
      logger_->warn("reparent " + label + " into central container failed");
    }
    if (application_registry_ != nullptr) {
      application_registry_->update_state(
          label, loom::integration::ApplicationState::Crashed, "reparent failed");
    }
    return;
  }

  // Toolkit clients (GTK/emacs) may restore their program-specified size
  // after being reparented. Force the embedded geometry by resizing again
  // and pinning the size hints to the host rectangle so the app fills the
  // central viewport instead of overflowing it.
  {
    XSizeHints size_hints = {};
    size_hints.flags = PMinSize | PMaxSize;
    size_hints.min_width = app_w;
    size_hints.min_height = app_h;
    size_hints.max_width = app_w;
    size_hints.max_height = app_h;
    XSetWMNormalHints(dpy, target, &size_hints);
    XResizeWindow(dpy, target, static_cast<unsigned int>(app_w),
                  static_cast<unsigned int>(app_h));
    XSync(dpy, False);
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

  policy_.register_started(label, pid);
  if (application_registry_ != nullptr) {
    application_registry_->record_window(label, static_cast<uint64_t>(target),
                                         pid);
    application_registry_->update_state(
        label, loom::integration::ApplicationState::Running, "embedded");
  }
  // Track the embedded target window so central geometry changes re-parent
  // / resize it safely (P1.2/P1.3).
  set_embedded_target(static_cast<uint64_t>(target));
  embedded_pids_.emplace_back(static_cast<uint64_t>(target), pid);
  if (application_host_ != nullptr) {
    application_host_->attach(label, pid, target);
  }
  sync_embedded_applications();
  {
    const int64_t start_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count();
    AppRun run;
    run.activity_id = "act-" + std::to_string(start_ms) + "-" +
                      std::to_string(++event_counter_);
    run.application_id = label;
    run.label = label;
    run.pid = pid;
    run.window_id = static_cast<uint64_t>(target);
    run.start_ms = start_ms;
    run.end_ms = 0;
    run.status = "Running";
    run.session_id = session_id_;
    run.correlation_id = run.activity_id;
    app_runs_.push_back(run);
    record_event("app.lifecycle",
                 "start activity_id=" + run.activity_id + " app=" + label +
                     " pid=" + std::to_string(pid) +
                     " window=" + std::to_string(run.window_id) +
                     " session=" + session_id_ + " app_id=" + label +
                     " corr=" + run.correlation_id + " status=Running");
  }
  record_event("desktop.app", "app=" + label);
  if (logger_) {
    char line[160];
    std::snprintf(line, sizeof(line),
                  "%s embedded under central container (id=0x%lx)",
                  label.c_str(), static_cast<unsigned long>(target));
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
  init_spatial_panels();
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
      // layout consistent (P1.1/P1.2). The monitor thread records the result
      // and signals the UI loop; the UI loop applies the reconciliation so the
      // layout model is only touched on the UI thread (P0-D, avoids a
      // shared-layout race with the render/sync threads).
      bool geometry_changed = result.added.size() != 0 ||
                              result.removed.size() != 0 ||
                              result.outputs.size() != last_monitor_scan_outputs_.size();
      if (!geometry_changed) {
        for (std::size_t i = 0; i < result.outputs.size(); ++i) {
          const graphics::MonitorInfo& prev = last_monitor_scan_outputs_[i];
          const graphics::MonitorInfo& curr = result.outputs[i];
          if (prev.name != curr.name || prev.x != curr.x ||
              prev.y != curr.y || prev.w != curr.w ||
              prev.h != curr.h || prev.refresh_hz != curr.refresh_hz ||
              prev.primary != curr.primary) {
            geometry_changed = true;
            break;
          }
        }
      }
      if (geometry_changed) {
        last_monitor_scan_outputs_ = result.outputs;
        store_display_scan(result, true);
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
  record_event("desktop.ready",
               "regions=" + std::to_string(regions.size()) +
                   " spatial=" + std::to_string(spatial_panels_.size()) +
                   " monitors=" + std::to_string(scan_result.outputs.size()));
}

void LoomDesktop::store_display_scan(const graphics::Monitors::ScanResult& result,
                                       bool primary_changed) {
  scan_mutex_.lock();
  latest_scan_ = result;
  display_change_pending_ = primary_changed;
  scan_mutex_.unlock();
}

void LoomDesktop::apply_pending_display_change() {
  scan_mutex_.lock();
  const bool pending = display_change_pending_;
  scan_mutex_.unlock();
  if (!pending) {
    return;
  }
  display_change_pending_ = false;
  const graphics::Monitors::ScanResult result = latest_scan_;
  resize_main_for_display_change(result, true);
  for (const auto& output : result.outputs) {
    record_event("desktop.monitor.changed",
                 "monitor=" + output.name + " width=" +
                     std::to_string(output.w) + " height=" +
                     std::to_string(output.h) + " x=" +
                     std::to_string(output.x) + " y=" +
                     std::to_string(output.y) + " primary=" +
                     std::to_string(output.primary ? 1 : 0) + " status=connected");
  }
}

void LoomDesktop::revert_fullscreen() {
  // Releases the current fullscreen mapping (WM_UNMAPPING / UnmapNotify):
  // clear fullscreen state, keep geometry, restore pointer focus to the main
  // window (P0-A).
  fullscreen_active_ = false;
  Display* dpy = display_.display();
  XSetInputFocus(dpy, main_window_id_, RevertToParent, CurrentTime);
  XSync(dpy, False);
  if (logger_) {
    logger_->info(
        "fullscreen released (WM_UNMAPPING/UnmapNotify); mapping reverted");
  }
}

bool LoomDesktop::handle_main_window_event(XEvent& event) {
  Display* dpy = display_.display();
  Atom fullscreen_atom = XInternAtom(dpy, "WM_FULLSCREEN", False);
  Atom unmapping_atom = XInternAtom(dpy, "WM_UNMAPPING", False);
  Atom delete_atom = XInternAtom(dpy, "WM_DELETE_WINDOW", False);

  // Window close / destroy requests.
  if (event.type == DestroyNotify) {
    return true;
  }
  if (event.type == ClientMessage && event.xclient.message_type == delete_atom) {
    return true;
  }
  if (event.type == UnmapNotify) {
    revert_fullscreen();
    sync_layout_children();
    sync_embedded_applications();
    return true;
  }
  if (event.type == MapNotify) {
    sync_layout_children();
    sync_embedded_applications();
    return true;
  }
  if (event.type == ClientMessage) {
    // WM_FULLSCREEN / WM_UNMAPPING requests arrive as ClientMessages with
    // message_type equal to the atom. (This X11 install does not expose
    // XGetClientProperty in the trimmed headers; the standard atom protocol
    // mapping is used.)
    bool fullscreen_requested =
        event.xclient.message_type == fullscreen_atom;
    bool unmapping = event.xclient.message_type == unmapping_atom;
    if (unmapping) {
      revert_fullscreen();
      return true;
    }
    if (fullscreen_requested) {
      apply_fullscreen_mode();
      return true;
    }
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
  return false;
}

void LoomDesktop::handle_window_manager_event(XEvent& event) {
  if (window_manager_ != nullptr) {
    window_manager_->handle_event(event);
  }
}

namespace {
// Silences BadWindow errors while probing whether an embedded client is
// still alive (XGetWindowAttributes on a destroyed window would otherwise
// print to stderr through the default error handler).
int silent_x_error_handler(Display*, XErrorEvent*) { return 0; }
}  // namespace

bool LoomDesktop::pump_until_close(int timeout_ms) {
  ui_thread_id_ = std::this_thread::get_id();
  Display* dpy = display_.display();
  // Throttled frame-render log timestamp (steady clock); first render
  // prints immediately, then one line every kFrameLogIntervalMs.
  static std::chrono::steady_clock::time_point last_frame_log_time{};
  const auto begin = std::chrono::steady_clock::now();
  auto last_render = begin;
  static std::chrono::steady_clock::time_point last_focus_check{};
  while (true) {
    process_pending_application_actions();
    poll_scheduler_completion();
    apply_pending_display_change();
    // Border animation follows focus every frame, even when no application is
    // embedded (otherwise the phase would stay frozen at its last state).
    if (!command_mode_ && !help_open_ && !manual_open_ &&
        spatial_panels_.size() > kCentralIndex &&
        spatial_panels_[kCentralIndex].enabled &&
        spatial_panels_[kCentralIndex].renderer != nullptr) {
      spatial_panels_[kCentralIndex].renderer->set_border_animated(
          dock_host_ == kCentralIndex && !embedded_targets_.empty());
    }
    // Keep keyboard focus on the embedded application while the central
    // viewport is active. Embedded clients (xterm/vim/emacs) may lose focus
    // when they map new sub-windows or when the pointer-driven focus reverts
    // to the root; restore it at a low rate so typing always reaches the app.
    if (!command_mode_ && !help_open_ && !manual_open_ &&
        !embedded_targets_.empty()) {
      const auto focus_now = std::chrono::steady_clock::now();
      if (last_focus_check.time_since_epoch().count() == 0 ||
          std::chrono::duration_cast<std::chrono::milliseconds>(
              focus_now - last_focus_check)
                  .count() >= 500) {
        last_focus_check = focus_now;
        Window focus_window = None;
        int revert_to = 0;
        XGetInputFocus(dpy, &focus_window, &revert_to);
        bool focus_on_embedded = false;
        for (uint64_t target : embedded_targets_) {
          if (target == focus_window) {
            focus_on_embedded = true;
            break;
          }
        }
        if (!focus_on_embedded) {
          focus_embedded_application();
        }
        // Keep the embedded application sized to the central viewport.
        // Toolkit clients (emacs) can restore their program-specified size
        // after being reparented; re-assert the host rectangle so the app
        // fills the viewport instead of leaving a gap.
        {
          int app_x = 0;
          int app_y = 0;
          int app_w = 0;
          int app_h = 0;
          application_rect(app_x, app_y, app_w, app_h);
          for (uint64_t target : embedded_targets_) {
            XWindowAttributes attrs{};
            if (XGetWindowAttributes(dpy, target, &attrs) == 0) {
              continue;
            }
            if (attrs.width != app_w || attrs.height != app_h) {
              XResizeWindow(dpy, target, static_cast<unsigned int>(app_w),
                            static_cast<unsigned int>(app_h));
            }
          }
        }
        // Window-level multi-instance: pick up extra top-level windows mapped
        // by a tracked PID so each window gets its own activity interval.
        poll_embedded_windows();
        // Reap embedded clients that exited on their own: without this the
        // central viewport and profile keep pointing at a dead program.
        XSetErrorHandler(silent_x_error_handler);
        bool embedded_dead = false;
        for (uint64_t target : embedded_targets_) {
          XWindowAttributes attrs{};
          if (XGetWindowAttributes(dpy, target, &attrs) == 0) {
            embedded_dead = true;
            break;
          }
        }
        // Never restore the default handler: a dead embedded client can
        // raise BadWindow while we clean up, and the default Xlib handler
        // would terminate the whole desktop.
        XSetErrorHandler(loom::x11::x_error_report);
        if (embedded_dead) {
          sync_embedded_applications();
        }
      }
    }
    if (timeout_ms > 0) {
      const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - begin);
      if (elapsed.count() >= timeout_ms) {
        return true;  // clean close by deadline
      }
    }
    XSync(dpy, False);
    bool processed_events = false;
    while (XPending(dpy) > 0) {
      XEvent event;
      // XNextEvent returns nonzero when an X protocol error was queued; this
      // does not mean the window is gone, so log and keep pumping.
      if (XNextEvent(dpy, &event) != 0) {
        if (logger_) {
          logger_->warn("XNextEvent reported an X protocol error; continuing");
        }
        break;
      }
      processed_events = true;
      if (window_manager_ != nullptr) {
        window_manager_->handle_event(event);
      }
      if (event.type == MapRequest || event.type == ConfigureRequest) {
        continue;
      }
      auto main_window_event = [&](const XEvent& ev) {
        switch (ev.type) {
          case ClientMessage:
            return ev.xclient.window == main_window_id_;
          case DestroyNotify:
            return ev.xdestroywindow.window == main_window_id_;
          case MapNotify:
            return ev.xmap.window == main_window_id_;
          case UnmapNotify:
            return ev.xunmap.window == main_window_id_;
          case ConfigureNotify:
            return ev.xconfigure.window == main_window_id_;
          default:
            return false;
        }
      };
      if (main_window_event(event)) {
        handle_main_window_event(event);
      } else if (event.type == KeyPress &&
                 (command_mode_ ||
                  event.xkey.window == main_window_id_ ||
                  event.xkey.window == DefaultRootWindow(dpy))) {
        handle_desktop_key(event);
      } else {
        // ADR-0008: pointer/key events for embedded GLX panels (timeline).
        handle_spatial_event(event);
      }
    }

    const auto now = std::chrono::steady_clock::now();
    const int64_t since_render_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - last_render)
            .count();
    if (!processed_events || since_render_ms >= 16) {
      if (logger_ && frame_stats_.frames() > 0) {
        const int64_t elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now - last_frame_log_time)
                .count();
        if (elapsed_ms >= kFrameLogIntervalMs) {
          last_frame_log_time = now;
          std::printf("[loom] frame render:\n%s",
                      frame_stats_.summary().c_str());
        }
      }
      renderer_.render_frame();
      render_spatial_panels();
      last_render = now;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
}

void LoomDesktop::pump_forever() {
  ui_thread_id_ = std::this_thread::get_id();
  while (true) {
    process_pending_application_actions();
    apply_pending_display_change();
    Display* dpy = display_.display();
    XSync(dpy, False);
    while (XPending(dpy) > 0) {
      XEvent event;
      XNextEvent(dpy, &event);
      if (window_manager_ != nullptr) {
        window_manager_->handle_event(event);
      }
    }
    std::this_thread::yield();
  }
}

}  // namespace loom::desktop
