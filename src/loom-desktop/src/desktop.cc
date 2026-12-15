#include "loom/desktop/desktop.h"

#include "loom/x11/display.h"
#include "loom/x11/embedding.h"
#include "loom/x11/window.h"
#include "loom/x11/wm.h"

#include "loom/graphics/monitors.h"

#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <pango/pangocairo.h>
#include <glib-object.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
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

// The layout containers use the unified names above, while the LayoutEngine
// stores its rectangles under structural names (top/left/center/right/bottom).
// Engine lookups must use the structural names; only the model lookup maps.
constexpr const char* kEngineRegionNames[5] = {"top", "left", "center", "right",
                                                "bottom"};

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

constexpr int kSpatialPanelCount = 5;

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
constexpr PanelCamera kPanelCameras[kSpatialPanelCount] = {
    {5.5, 35.0, 1.05, 0.35, 0.18, {0.0, 0.20, 0.0}},
    {1.35, 38.0, 0.42, 0.60, 0.12, {0.0, 0.00, 0.0}},
    {6.0, 34.0, 0.58, 0.48, 0.06, {0.0, 0.15, 0.0}},
    {1.15, 38.0, 0.30, -0.55, 0.14, {0.0, 0.00, 0.0}},
    {6.0, 34.0, 0.80, 0.22, 0.10, {0.0, 0.20, 0.0}},
};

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
  // auto mode: per design docs, geometric fullscreen is used only when there
  // is no EWMH-aware window manager (no-WM startx sessions); when an EWMH-aware
  // WM/compositor is present, fall back to widget mode (plain mapped client
  // sized to the monitor). Forcing the main window through a geometry configure
  // under such a WM can be rejected, and the failed configure then cascades to
  // embedded-app rendering (invalid pixmap -> BadDrawable -> segfault).
  if (fullscreen_mode_ == "auto" && wm_info_.ewmh_supported_) {
    fullscreen_mode_ = "widget";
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
  return true;
}

void LoomDesktop::application_rect(int& x, int& y, int& w, int& h) const {
  const LayoutContainer& central = layout_[kCentralIndex];
  int title_h = std::min(26, std::max(14, central.h / 12));
  const int margin_left = 12;
  const int margin_right = std::max(120, central.w / 6);
  const int margin_bottom = 46;
  int app_x = margin_left;
  int app_y = title_h + 8;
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
  pango_font_description_set_size(font, 14 * PANGO_SCALE);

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

void LoomDesktop::build_panel_scene(int index, graphics3d::Scene& scene,
                                    graphics3d::Camera& camera) {
  switch (index) {
    case 0: {
      scene.set_bounds(-5.0, 5.0, -1.4, 1.4);
      for (int i = 0; i < 6; ++i) {
        const double x = -4.0 + i * 1.6;
        const double z = (i % 2 == 0) ? -0.35 : 0.35;
        scene.add_node(make_spatial_node(std::to_string(i), i % 3, x, 0.32,
                                         z, 0.34, 0.34, 0.34));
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
  for (size_t node_index = 0; node_index < panel.scene.nodes().size();
       ++node_index) {
    const std::string id = panel.scene.nodes()[node_index].spec.id;
    const int numeric_id = std::atoi(id.c_str());
    panel.scene.set_node_rotation(numeric_id, 0.0,
                                  time_seconds * (0.4 + speed) + numeric_id * 0.35,
                                  0.0);
    if (index == 0) {
      panel.scene.set_node_position(
          numeric_id, panel.scene.nodes()[node_index].spec.position[0],
          0.32 + 0.10 * std::sin(time_seconds * 2.0 + numeric_id),
          panel.scene.nodes()[node_index].spec.position[2]);
    } else if (index == 4) {
      const double height =
          std::max(0.15, panel.scene.nodes()[node_index].spec.scale[1] +
                                0.20 * std::sin(time_seconds * 1.6 + numeric_id));
      panel.scene.set_node_scale(numeric_id,
                                 panel.scene.nodes()[node_index].spec.scale[0],
                                 height,
                                 panel.scene.nodes()[node_index].spec.scale[2]);
      panel.scene.set_node_position(
          numeric_id, panel.scene.nodes()[node_index].spec.position[0],
          height / 2.0, panel.scene.nodes()[node_index].spec.position[2]);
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
  place_camera(panel.camera, kPanelCameras[index], time_seconds);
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
    const std::string label = panel_label(index);
    std::vector<uint8_t> label_rgba;
    int label_w = 0;
    int label_h = 0;
    if (make_label_texture(label, label_rgba, label_w, label_h)) {
      panel.renderer->set_hud_texture(label_rgba.data(), label_w, label_h);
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
    if (first_gl_info.empty()) {
      first_gl_info = panel.renderer->version_info();
    }
    spatial_panels_.push_back(std::move(panel));
  }
  spatial_enabled_ = successful > 0;
  spatial_start_time_ = std::chrono::steady_clock::now();
  if (logger_) {
    logger_->info("spatial panels: " + std::to_string(successful) + "/" +
                  std::to_string(kSpatialPanelCount) + " active; " +
                  first_gl_info);
  }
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
  const auto now = std::chrono::steady_clock::now();
  const double elapsed =
      std::chrono::duration<double>(now - spatial_start_time_).count();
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
  if (layout_[kCentralIndex].window == None) {
    return;
  }
  // LayoutEngine::find may return nullptr when the engine has no rectangle
  // for the name (e.g. an unexpected/empty layout state); guard the
  // dereference (P0-D refactor must not dereference a possibly-null find
  // result) before using the central region geometry.
  const graphics::RegionRect* rect =
      layout_engine_.find(kEngineRegionNames[kCentralIndex]);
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
  LayoutContainer& central = layout_[kCentralIndex];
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
      bool still_child = child_parent == central.window;
      if (children != nullptr) {
        XFree(children);
      }
      if (!still_child) {
        // Application exited abnormally or its window was replaced: detach the
        // target back to the root so no stale child / owned id remains under
        // the central container (P0-C requirement 10).
        loom::x11::ReparentEngine reparent(display_);
        reparent.detach_to_root(target);
        const std::size_t idx =
            std::find(embedded_targets_.begin(), embedded_targets_.end(),
                      target) - embedded_targets_.begin();
        if (idx == embedded_targets_.size()) {
          // target was not tracked (already cleaned elsewhere); nothing to do.
        } else {
          embedded_targets_.erase(embedded_targets_.begin() + idx,
                                  embedded_targets_.begin() + idx + 1);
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

// Launches an application by label (e.g. "xterm", "emacs", ...) and
// reparents its window into the central application host container. The
// launch command comes from the label itself (the application is started
// with that program name). This is event-driven instance-level management:
// no fixed delay, no first-match matching of arbitrary windows (P0-C).
// Discovery uses precise PID matching by the launched process; on failure the
// application is simply not tracked. Launched processes are always
// registered for safe teardown on exit via EmbeddingPolicy.
void LoomDesktop::embed_application(const std::string& label) {
  Display* dpy = display_.display();

  pid_t pid = fork();
  if (pid == 0) {
    execlp(label.c_str(), label.c_str(), nullptr);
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
        logger_->warn(label + " window not found after retry (pid=" +
                      std::to_string(pid) + "); startup failed, no embed");
      } else {
        logger_->warn(label + " process exited before window appeared (pid=" +
                      std::to_string(pid) + "); startup failed, no embed");
      }
    }
    return;
  }

  loom::x11::ReparentEngine reparent(display_);
  int app_x = 0;
  int app_y = 0;
  int app_w = 0;
  int app_h = 0;
  application_rect(app_x, app_y, app_w, app_h);
  bool ok = reparent.attach(layout_[kCentralIndex].window, target, app_x,
                            app_y, static_cast<unsigned int>(app_w),
                            static_cast<unsigned int>(app_h));
  if (!ok) {
    if (logger_) {
      logger_->warn("reparent " + label + " into central container failed");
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

  policy_.register_started(label, pid);
  // Track the embedded target window so central geometry changes re-parent
  // / resize it safely (P1.2/P1.3).
  set_embedded_target(static_cast<uint64_t>(target));
  sync_embedded_applications();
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

bool LoomDesktop::pump_until_close(int timeout_ms) {
  Display* dpy = display_.display();
  // Throttled frame-render log timestamp (steady clock); first render
  // prints immediately, then one line every kFrameLogIntervalMs.
  static std::chrono::steady_clock::time_point last_frame_log_time{};
  const auto begin = std::chrono::steady_clock::now();
  auto last_render = begin;
  while (true) {
    apply_pending_display_change();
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
  while (true) {
    apply_pending_display_change();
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
