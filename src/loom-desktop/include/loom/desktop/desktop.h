#pragma once

#include "loom/desktop/config.h"
#include "loom/desktop/embedding_policy.h"
#include "loom/desktop/logging.h"
#include "loom/x11/display.h"
#include "loom/x11/window.h"

#include <memory>
#include <string>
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
};

}  // namespace loom::desktop
