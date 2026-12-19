#include "loom/x11/display.h"

#include <X11/Xlib.h>

#include <atomic>
#include <cstdio>
#include <stdexcept>

namespace loom::x11 {

namespace {
std::atomic<int> g_last_error_serial{0};
bool g_handler_installed = false;
}  // namespace

int x_error_report(Display* display, XErrorEvent* event) {
  char text[256] = {0};
  XGetErrorText(display, event->error_code, text, sizeof(text));
  std::fprintf(stderr,
               "loom-x11: X error serial=%lu code=%d (%s) request=%d/%d "
               "resource=0x%lx\n",
               event->serial, event->error_code, text, event->request_code,
               event->minor_code, event->resourceid);
  g_last_error_serial.store(static_cast<int>(event->serial));
  return 0;
}

int last_x_error_serial() { return g_last_error_serial.load(); }

void DisplayConnection::install_error_handler() {
  if (!g_handler_installed) {
    XSetErrorHandler(x_error_report);
    g_handler_installed = true;
  }
}

DisplayConnection::DisplayConnection(const std::string& display_name) {
  // The desktop uses the display from the UI thread and a background monitor
  // thread. Xlib is not thread-safe unless this is called before any other
  // Xlib function in the process.
  XInitThreads();
  install_error_handler();
  display_ = XOpenDisplay(display_name.empty() ? nullptr : display_name.c_str());
  if (display_ == nullptr) {
    std::fprintf(
        stderr,
        "loom-x11: failed to open X display %s (DISPLAY=%s)\n",
        display_name.empty() ? "(default)" : display_name.c_str(),
        display_name.empty() ? "(unset)" : display_name.c_str());
    throw std::runtime_error("cannot open X display");
  }
  screen_ = DefaultScreen(display_);
}

DisplayConnection::~DisplayConnection() {
  if (display_ != nullptr) {
    XCloseDisplay(display_);
  }
}

}  // namespace loom::x11
