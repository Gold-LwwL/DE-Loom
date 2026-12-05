#pragma once

#include "loom/x11/display.h"

#include <X11/Xlib.h>

namespace loom::x11 {

// Minimal X11 window with RAII ownership and a small event pump.
// Owns the window resource and removes it from the display on destruction.
class BasicWindow {
 public:
  BasicWindow(DisplayConnection& display, int width, int height,
              const std::string& title, bool override_redirect = false);
  ~BasicWindow();

  BasicWindow(const BasicWindow&) = delete;
  BasicWindow& operator=(const BasicWindow&) = delete;

  Window window_id() const { return window_; }

  // Pump events until the window is closed. Returns false when the window
  // has been destroyed (WM_DELETE_WINDOW or DestroyNotify), and counts
  // the events handled.
  bool pump();

  unsigned expose_count() const { return expose_count_; }
  unsigned key_count() const { return key_count_; }
  unsigned configure_count() const { return configure_count_; }

 private:
  void handle_event(Display* display, XEvent& event);

  DisplayConnection& display_;
  Window window_ = None;
  unsigned expose_count_ = 0;
  unsigned key_count_ = 0;
  unsigned configure_count_ = 0;
};

}  // namespace loom::x11
