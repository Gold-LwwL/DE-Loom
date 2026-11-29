#pragma once

#include "loom/desktop/config.h"
#include "loom/desktop/embedding_policy.h"
#include "loom/desktop/logging.h"
#include "loom/graphics/layout.h"
#include "loom/graphics/monitors.h"
#include "loom/graphics/renderer.h"
#include "loom/graphics/roles.h"
#include "loom/x11/display.h"
#include "loom/x11/window.h"

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <sys/types.h>

namespace loom::desktop {

// A structural layout container inside the desktop main window. Only
// visibility/geometry structure is provided in P1; layout algorithms are P2.
struct LayoutContainer {
  Window window = None;
  std::string name;
  bool visible = true;
};

// Loom desktop: unified desktop main window + basic layout containers +
// central application host container. Embedded applications are reparented
// under the central container (real X11 embedding) and their launched processes
// are tracked for safe teardown on exit (never kill unrelated processes).
class LoomDesktop {
 public:
  explicit LoomDesktop(const DesktopConfig& config, Logging* logger = nullptr);
  ~LoomDesktop();

  LoomDesktop(const LoomDesktop&) = delete;
  LoomDesktop& operator=(const LoomDesktop&) = delete;

  // Creates the unified desktop main window and the basic layout containers
  // (header, navigation, central viewport/host, context, timeline).
  void create_layout();

  // Launches an embedded application (default xterm) and reparents it into
  // the central container; registers the launched process with the policy.
  void embed_xterm(bool force = true);

  // Initializes the P2 graphics layer: layout engine, Cairo/Pango renderer
  // for region windows, frame statistics, display roles and a background
  // monitor scan (never blocks the UI event loop).
  void init_graphics();

  // Pumps the main window event loop until the window is closed or
  // destroyed (WM_DELETE_WINDOW). If timeout_ms > 0, closes cleanly after
  // the deadline (used by validation runs; same close path).
  bool pump_until_close(int timeout_ms = 0);

  // Pumps the main window event loop forever (interactive mode).
  void pump_forever();

  EmbeddingPolicy& embedding_policy() { return policy_; }

  const std::string& title() const { return title_; }

  // Diagnostic access to layout containers by index (0=header, 1=navigation,
  // 2=central, 3=context, 4=timeline).
  const LayoutContainer& container(int index) const { return layout_[index]; }

  // Optional logger set by the bootstrap; used for diagnostics.
  Logging* logger() { return logger_; }

  // Access to the desktop X11 display connection (owned by the desktop).
  loom::x11::DisplayConnection* display_conn() { return &display_; }

  // Frame statistics summary (for shutdown diagnostics).
  std::string frame_stats_summary() const {
    return frame_stats_.summary();
  }

 private:
  void create_container(LayoutContainer& target);

  x11::DisplayConnection display_;
  std::string title_;
  LayoutContainer layout_[5];  // header, navigation, central, context, timeline
  EmbeddingPolicy policy_;
  Logging* logger_ = nullptr;

  // Ownership of the unified desktop main window (keeps it alive for the
  // whole desktop lifetime).
  std::unique_ptr<x11::BasicWindow> main_window_;
  Window main_window_id_ = None;

  // P2 graphics layer.
  graphics::LayoutEngine layout_engine_;
  graphics::Renderer renderer_;
  graphics::FrameStats frame_stats_;
  graphics::Monitors monitors_;
  graphics::DisplayRoles roles_;
  std::thread monitor_thread_;
  bool monitor_running_ = false;
};

}  // namespace loom::desktop
