#include "loom/x11/wm.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cstring>

namespace loom::x11 {

namespace {

// Reads an atom property value as UTF-8 text (used for root WM_CLASS).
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

// Atom presence check for EWMH client-shell metadata. XGetProperty on the
// root window reports an atom when the server has stored it there (classic
// window managers set WM_CLASS/WM_EXIT; compositors set _NET_SUPPORTING_WM_CM,
// Xwayland sets _NET_WM_CLIENT_LIST, etc.). This build has no atom-by-name
// lookup (XGetAtom), so presence is probed by property read on the root.
bool atom_present(Display* dpy, Window window, const char* atom_name) {
  Atom atom = XInternAtom(dpy, atom_name, False);
  if (atom == None) {
    return false;
  }
  Atom actual_type = None;
  int actual_format = 0;
  unsigned long nitems = 0;
  unsigned long bytes_after = 0;
  unsigned char* data = nullptr;
  const int status =
      XGetWindowProperty(dpy, window, atom, 0, 1, False, AnyPropertyType,
                         &actual_type, &actual_format, &nitems, &bytes_after,
                         &data);
  if (status != Success || data == nullptr || nitems == 0) {
    return false;
  }
  XFree(data);
  return true;
}

}  // namespace

WmDetector::WmDetector(DisplayConnection& display) : display_(display) {}

WmInfo WmDetector::info() const {
  Display* dpy = display_.display();
  WmInfo info;
  Window root = DefaultRootWindow(dpy);

  // Coarse EWMH/window-manager presence: WM_CLASS on the root is set by
  // classic window managers and compositors.
  info.root_wm_class_ = string_property(dpy, root, "WM_CLASS");

  // WM_CM support: compositors advertise _NET_SUPPORTING_WM_CM; WM_CM atoms
  // are stored as root properties too. This is the signal that a client
  // fullscreen should be requested through XCHI_BASE_REDIRECT (EWMH client
  // shell) instead of raw window geometry or override-redirect.
  info.wm_cm_supported_ = atom_present(dpy, root, "_NET_SUPPORTING_WM_CM") ||
                          atom_present(dpy, root, "WM_CM");
  // Classic window managers advertise WM_ACTION/WM_EXIT through root
  // properties; presence implies an EWMH-aware classic WM.
  info.wm_action_supported_ = atom_present(dpy, root, "WM_ACTION") ||
                               atom_present(dpy, root, "WM_EXIT");
  // Server advertises EWMH client-shell metadata overall (coarse EWMH signal).
  info.ewmh_supported_ = !info.root_wm_class_.empty() ||
                         info.wm_cm_supported_;

  return info;
}

}  // namespace loom::x11
