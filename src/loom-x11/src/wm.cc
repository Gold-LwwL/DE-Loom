#include "loom/x11/wm.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <atomic>
#include <cstring>
#include <string>

namespace loom::x11 {

namespace {

std::string string_property(Display* dpy, Window window, const char* atom_name) {
  Atom atom = XInternAtom(dpy, atom_name, False);
  if (atom == None) {
    return {};
  }
  Atom actual_type = None;
  int actual_format = 0;
  unsigned long nitems = 0;
  unsigned long bytes_after = 0;
  unsigned char* data = nullptr;
  if (XGetWindowProperty(dpy, window, atom, 0, 4096, False, AnyPropertyType,
                         &actual_type, &actual_format, &nitems, &bytes_after,
                         &data) == Success && data != nullptr) {
    std::string value(reinterpret_cast<char*>(data), nitems);
    XFree(data);
    return value;
  }
  return {};
}

bool read_window_property(Display* dpy, Window window, const char* atom_name,
                          Window* out) {
  Atom atom = XInternAtom(dpy, atom_name, False);
  if (atom == None || out == nullptr) {
    return false;
  }
  Atom actual_type = None;
  int actual_format = 0;
  unsigned long nitems = 0;
  unsigned long bytes_after = 0;
  unsigned char* data = nullptr;
  const int status =
      XGetWindowProperty(dpy, window, atom, 0, 1, False, XA_WINDOW,
                         &actual_type, &actual_format, &nitems, &bytes_after,
                         &data);
  if (status != Success || data == nullptr || actual_format != 32 ||
      nitems != 1) {
    if (data != nullptr) {
      XFree(data);
    }
    return false;
  }
  *out = reinterpret_cast<Window*>(data)[0];
  XFree(data);
  return *out != None;
}

std::atomic<int> g_acquire_error_code{0};

int acquire_error_handler(Display*, XErrorEvent* event) {
  g_acquire_error_code.store(event->error_code);
  return 0;
}

}  // namespace

WmDetector::WmDetector(DisplayConnection& display) : display_(display) {}

WmInfo WmDetector::info() const {
  Display* dpy = display_.display();
  const int screen = display_.screen();
  Window root = RootWindow(dpy, screen);
  WmInfo info;

  Window wm_window = None;
  if (!read_window_property(dpy, root, "_NET_SUPPORTING_WM_CHECK",
                            &wm_window)) {
    info.detection_error_ = "root _NET_SUPPORTING_WM_CHECK missing";
    return info;
  }

  XWindowAttributes attrs;
  if (XGetWindowAttributes(dpy, wm_window, &attrs) == 0) {
    info.detection_error_ = "WM check window does not exist";
    return info;
  }

  Window self = None;
  if (!read_window_property(dpy, wm_window, "_NET_SUPPORTING_WM_CHECK",
                            &self) || self != wm_window) {
    info.detection_error_ = "WM check window does not point to itself";
    return info;
  }

  info.ewmh_supported_ = true;
  info.wm_check_window_ = wm_window;
  info.wm_name_ = string_property(dpy, wm_window, "_NET_WM_NAME");
  if (info.wm_name_.empty()) {
    info.wm_name_ = string_property(dpy, wm_window, "WM_NAME");
  }

  const std::string cm_atom_name =
      "_NET_WM_CM_S" + std::to_string(screen);
  Atom cm_atom = XInternAtom(dpy, cm_atom_name.c_str(), False);
  if (cm_atom != None && XGetSelectionOwner(dpy, cm_atom) != None) {
    info.compositor_selected_ = true;
  }

  return info;
}

bool acquire_substructure_redirect(DisplayConnection& display,
                                   std::string* error) {
  Display* dpy = display.display();
  Window root = RootWindow(dpy, display.screen());
  g_acquire_error_code.store(0);
  XErrorHandler previous = XSetErrorHandler(acquire_error_handler);
  XSelectInput(dpy, root, SubstructureRedirectMask | SubstructureNotifyMask);
  XSync(dpy, False);
  XSetErrorHandler(previous);

  const int code = g_acquire_error_code.load();
  if (code == BadAccess) {
    if (error != nullptr) {
      *error = "another window manager owns SubstructureRedirect";
    }
    return false;
  }
  if (code != 0) {
    if (error != nullptr) {
      *error = "XSelectInput failed with X error " + std::to_string(code);
    }
    return false;
  }
  return true;
}

void release_substructure_redirect(DisplayConnection& display) {
  Display* dpy = display.display();
  XSelectInput(dpy, RootWindow(dpy, display.screen()), 0);
  XSync(dpy, False);
}

}  // namespace loom::x11
