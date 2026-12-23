#pragma once

#include "loom/x11/display.h"

#include <string>

namespace loom::x11 {

// EWMH window manager capability detection (docs/05, P1.1: correct WM
// detection so fullscreen requests use the right X11 mechanism).
struct WmInfo {
  // True when root _NET_SUPPORTING_WM_CHECK points to an existing window
  // that points back to itself. This is the real EWMH window-manager signal.
  bool ewmh_supported() const { return ewmh_supported_; }

  // True when _NET_WM_CM_S<screen> has a selection owner.
  bool compositor_supported() const { return compositor_selected_; }

  // True when a real EWMH window manager is present.
  bool supports_window_management() const {
    return ewmh_supported_;
  }

  // The window advertised by _NET_SUPPORTING_WM_CHECK (None when absent).
  Window wm_check_window() const { return wm_check_window_; }

  // _NET_WM_NAME / WM_NAME of the window-manager check window.
  const std::string& wm_name() const { return wm_name_; }

  // Human-readable reason when detection failed.
  const std::string& detection_error() const { return detection_error_; }

  // Raw detection values (detection-only struct; values are derived facts
  // about the running X11 session).
  bool ewmh_supported_ = false;
  bool compositor_selected_ = false;
  Window wm_check_window_ = None;
  std::string wm_name_;
  std::string detection_error_;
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

// Acquires SubstructureRedirectMask on the root window. Returns false when
// another window manager already owns it. The error string is set on failure.
bool acquire_substructure_redirect(DisplayConnection& display,
                                   std::string* error = nullptr);

// Releases the redirect selected by acquire_substructure_redirect().
void release_substructure_redirect(DisplayConnection& display);

}  // namespace loom::x11
