#pragma once

#include "loom/x11/display.h"

#include <X11/Xlib.h>
#include <X11/Xatom.h>

#include <cstdint>
#include <string>
#include <vector>

namespace loom::x11 {

// Describes a discovered top-level X11 window on a display.
struct WindowInfo {
  Window window = None;
  Window parent = None;
  std::string name;
  bool is_viewable = false;
  int x = 0;
  int y = 0;
  unsigned int width = 0;
  unsigned int height = 0;
  std::string wm_class;
  bool override_redirect = false;
  unsigned long pid = 0;
};

// Discovers top-level client windows via the root window's _NET_CLIENT_LIST,
// then verifies each entry with XQueryTree so the returned parent window is
// the true current parent.
class WindowDiscoverer {
 public:
  explicit WindowDiscoverer(DisplayConnection& display);

  std::vector<WindowInfo> discover() const;

 private:
  DisplayConnection& display_;
};

// Attaches a client window into a host container via XReparentWindow.
// The caller must ensure the host and client exist and are mapped.
class ReparentEngine {
 public:
  explicit ReparentEngine(DisplayConnection& display);

  // Reparent client_window into host_window. By default the client is sized
  // to the host's current geometry; optional x/y/width/height place it at a
  // specific rectangle inside the host (used by the spatial central stage).
  // Zero width/height means "use the host size". Returns true on X success;
  // false on X error.
  bool attach(Window host_window, Window client_window, int x = 0, int y = 0,
              unsigned int width = 0, unsigned int height = 0);

  // Detach client_window back to the root window, restoring its original
  // size/position as provided. Returns true on X success.
  bool detach(Window client_window, int x, int y, unsigned int width,
              unsigned int height);

  // Moves a client window back to the display root, preserving its current
  // geometry (P0-C: cleanup of embedded targets after abnormal exit / window
  // replaced). Returns true on X success; false on error or when the window
  // does not exist.
  bool detach_to_root(Window client_window);

 private:
  DisplayConnection& display_;
};

// Reads the current geometry of a window.
struct WindowGeometry {
  int x = 0;
  int y = 0;
  unsigned int width = 0;
  unsigned int height = 0;
};

WindowGeometry get_window_geometry(DisplayConnection& display, Window window);

}  // namespace loom::x11
