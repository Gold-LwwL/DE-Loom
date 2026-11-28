#pragma once

#include <X11/Xlib.h>

#include <string>

namespace loom::x11 {

// RAII ownership of an X11 Display connection.
class DisplayConnection {
 public:
  explicit DisplayConnection(const std::string& display_name = "");
  ~DisplayConnection();

  DisplayConnection(const DisplayConnection&) = delete;
  DisplayConnection& operator=(const DisplayConnection&) = delete;

  Display* display() const { return display_; }

  int screen() const { return screen_; }

 private:
  static void install_error_handler();

  Display* display_ = nullptr;
  int screen_ = 0;
};

// Installs an Xlib error handler that reports X errors on stderr. Returns
// the recorded serial number of the last error (0 if none).
// Placement: once per process; subsequent DisplayConnection uses are fine.
int last_x_error_serial();
int x_error_report(Display* display, XErrorEvent* event);

}  // namespace loom::x11
