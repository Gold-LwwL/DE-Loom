#pragma once

#include "loom/x11/display.h"

#include <string>

namespace loom::x11 {

// EWMH window manager capability detection (docs/05, P1.1: correct WM
// detection so fullscreen requests use the right X11 mechanism).
struct WmInfo {
  // True when the X server advertises EWMH client-shell metadata, which
  // indicates an EWMH-aware WM or WM compositor (Xwayland, Compiz/KDE, ...)
  // is likely present.
  bool ewmh_supported() const { return ewmh_supported_; }

  // True when an EWMH-aware window manager compositor (WM_CM) is present.
  // With a CM, client fullscreen is normally requested through XInput2
  // XCHI_BASE_REDIRECT rather than window geometry.
  bool wm_cm_supported() const { return wm_cm_supported_; }

  // True when the X server advertises the WM_ACTION capability (classic
  // window managers).
  bool wm_action_supported() const { return wm_action_supported_; }

  // True when the X server advertises the WM_EXIT capability.
  bool wm_exit_supported() const { return wm_exit_supported_; }

  // True when the server advertises EWMH client-shell support in general.
  bool supports_window_management() const {
    return ewmh_supported_ && (wm_cm_supported_ || wm_action_supported_);
  }

  // WM_CLASS of the root window ("" when absent/unreadable).
  const std::string& root_wm_class() const { return root_wm_class_; }

  // Raw detection values (detection-only struct; values are derived facts
  // about the running X11 session).
  bool ewmh_supported_ = false;
  bool wm_cm_supported_ = false;
  bool wm_action_supported_ = false;
  bool wm_exit_supported_ = false;
  std::string root_wm_class_;
};

// Detects the running X11 session's EWMH window manager capabilities from
// the root window's atoms. Detection is read-only and idempotent.
class WmDetector {
 public:
  explicit WmDetector(DisplayConnection& display);

  WmInfo info() const;

 private:
  DisplayConnection& display_;
};

}  // namespace loom::x11
