#include "loom/x11/embedding.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cstdio>
#include <string>
#include <vector>

namespace loom::x11 {

namespace {

// Reads an atom property and returns its value as UTF-8 text, or "" if
// absent. X11 properties can be STRING with embedded NUL separators.
std::string read_atom_property(Display* dpy, Window window, const char* atom_name) {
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

// Reads a 32-bit CARDINAL/pid property (_NET_WM_PID); returns 0 if absent.
unsigned long read_pid_property(Display* dpy, Window window) {
  Atom atom = XInternAtom(dpy, "_NET_WM_PID", False);
  if (atom == None) {
    return 0;
  }
  Atom actual_type = None;
  int actual_format = 0;
  unsigned long nitems = 0;
  unsigned long bytes_after = 0;
  unsigned char* data = nullptr;

  if (XGetWindowProperty(dpy, window, atom, 0, 1, False, XA_CARDINAL,
                         &actual_type, &actual_format, &nitems, &bytes_after,
                         &data) == Success && data != nullptr) {
    unsigned long pid = 0;
    if (actual_format == 32 && nitems >= 1) {
      pid = static_cast<unsigned long*>(static_cast<void*>(data))[0];
    }
    XFree(data);
    return pid;
  }
  return 0;
}

}  // namespace

WindowDiscoverer::WindowDiscoverer(DisplayConnection& display)
    : display_(display) {}

std::vector<WindowInfo> WindowDiscoverer::discover() const {
  Display* dpy = display_.display();
  Window root = DefaultRootWindow(dpy);

  std::vector<WindowInfo> infos;

  // Top-level children of the root window. With a reparenting window manager,
  // client windows may live under frames; this discoverer records the true
  // current parent for each child instead of assuming the root.
  Window root_return = None;
  Window parent_return = None;
  Window* children = nullptr;
  unsigned int nchildren = 0;

  if (XQueryTree(dpy, root, &root_return, &parent_return, &children, &nchildren) != 0) {
    for (unsigned int i = 0; children != nullptr && i < nchildren; ++i) {
      Window child = children[i];
      WindowInfo info;
      info.window = child;

      // Resolve each child's true parent via its own XQueryTree.
      Window child_parent = None;
      Window dummy_root = None;
      Window* dummy_children = nullptr;
      unsigned int dummy_nchildren = 0;
      XQueryTree(dpy, child, &dummy_root, &child_parent, &dummy_children,
                 &dummy_nchildren);
      info.parent = child_parent;

      XWindowAttributes attrs;
      if (XGetWindowAttributes(dpy, child, &attrs) != 0) {
        info.is_viewable = attrs.map_state == IsViewable;
        info.x = attrs.x;
        info.y = attrs.y;
        info.width = attrs.width;
        info.height = attrs.height;
        info.override_redirect = attrs.override_redirect != 0;
      }

      std::string name = read_atom_property(dpy, child, "_NET_WM_NAME");
      if (name.empty()) {
        name = read_atom_property(dpy, child, "WM_NAME");
      }
      info.name = name;
      info.wm_class = read_atom_property(dpy, child, "WM_CLASS");
      info.pid = read_pid_property(dpy, child);
      infos.push_back(info);
    }
    if (children != nullptr) {
      XFree(children);
    }
  } else {
    std::fprintf(stderr, "loom-x11: XQueryTree failed\n");
  }
  return infos;
}

ReparentEngine::ReparentEngine(DisplayConnection& display)
    : display_(display) {}

bool ReparentEngine::attach(Window host_window, Window client_window, int x,
                            int y, unsigned int width, unsigned int height) {
  Display* dpy = display_.display();
  if (host_window == None || client_window == None) {
    return false;
  }

  XWindowAttributes client_attrs;
  if (XGetWindowAttributes(dpy, client_window, &client_attrs) == 0) {
    return false;
  }
  if (client_attrs.override_redirect) {
    return false;
  }

  WindowGeometry host = get_window_geometry(display_, host_window);
  if (width == 0) {
    width = host.width;
  }
  if (height == 0) {
    height = host.height;
  }

  // If the client is already embedded in this host, keep the existing
  // parent/link state and only apply the new geometry. Re-running
  // unmap/reparent/map can make toolkit clients restore their previous
  // program-specified size instead of accepting the host geometry.
  Window query_root = None;
  Window query_parent = None;
  Window* query_children = nullptr;
  unsigned int query_child_count = 0;
  XQueryTree(dpy, client_window, &query_root, &query_parent,
             &query_children, &query_child_count);
  const bool already_child =
      query_parent == host_window && query_root == DefaultRootWindow(dpy);
  if (query_children != nullptr) {
    XFree(query_children);
  }

  if (!already_child) {
    // Unmap the client, reparent into the host, then remap and size it.
    XUnmapWindow(dpy, client_window);
    XSync(dpy, False);

    const int error_before = last_x_error_serial();
    XReparentWindow(dpy, client_window, host_window, 0, 0);
    XSync(dpy, False);
    if (last_x_error_serial() != error_before) {
      return false;
    }
    Window root_return = None;
    Window parent_return = None;
    Window* children = nullptr;
    unsigned int child_count = 0;
    if (XQueryTree(dpy, client_window, &root_return, &parent_return, &children,
                   &child_count) == 0) {
      return false;
    }
    if (children != nullptr) {
      XFree(children);
    }
    if (parent_return != host_window) {
      return false;
    }
    XMapWindow(dpy, client_window);
  }

  // Place/size the client at the requested rectangle inside the host.
  XWindowChanges changes;
  changes.x = x;
  changes.y = y;
  changes.width = static_cast<int>(width);
  changes.height = static_cast<int>(height);
  if (XConfigureWindow(dpy, client_window, CWX | CWY | CWWidth | CWHeight,
                       &changes) == 0) {
    return false;
  }
  XRaiseWindow(dpy, client_window);
  XSync(dpy, False);

  Window root_return = None;
  Window parent_return = None;
  Window* children = nullptr;
  unsigned int child_count = 0;
  if (XQueryTree(dpy, client_window, &root_return, &parent_return, &children,
                 &child_count) == 0) {
    return false;
  }
  if (children != nullptr) {
    XFree(children);
  }
  if (parent_return != host_window) {
    return false;
  }
  return true;
}

bool ReparentEngine::detach(Window client_window, int x, int y,
                            unsigned int width, unsigned int height) {
  Display* dpy = display_.display();
  if (client_window == None) {
    return false;
  }

  XWindowChanges changes;
  changes.width = static_cast<int>(width);
  changes.height = static_cast<int>(height);
  if (XConfigureWindow(dpy, client_window, CWWidth | CWHeight, &changes) == 0) {
    return false;
  }

  Window root = DefaultRootWindow(dpy);
  // Move the client back to the root (temporary parent is the display root).
  const int error_before = last_x_error_serial();
  XReparentWindow(dpy, client_window, root, x, y);
  XSync(dpy, False);
  if (last_x_error_serial() != error_before) {
    return false;
  }
  Window root_return = None;
  Window parent_return = None;
  Window* children = nullptr;
  unsigned int child_count = 0;
  if (XQueryTree(dpy, client_window, &root_return, &parent_return, &children,
                 &child_count) == 0) {
    return false;
  }
  if (children != nullptr) {
    XFree(children);
  }
  if (parent_return != root) {
    return false;
  }
  XMapWindow(dpy, client_window);
  XSync(dpy, False);
  return true;
}

bool ReparentEngine::detach_to_root(Window client_window) {
  Display* dpy = display_.display();
  if (client_window == None) {
    return false;
  }

  XWindowAttributes attrs;
  // XGetWindowAttributes returns nonzero on success; 0 on failure.
  if (XGetWindowAttributes(dpy, client_window, &attrs) != 0) {
    // Window already gone; nothing to move back.
    return false;
  }

  Window root = DefaultRootWindow(dpy);
  Window ret = None;
  Window parent = None;
  Window* children = nullptr;
  unsigned int nchildren = 0;
  XQueryTree(dpy, client_window, &ret, &parent, &children, &nchildren);
  if (children != nullptr) {
    XFree(children);
  }

  // Move the client back to the root, preserving its current geometry.
  const int error_before = last_x_error_serial();
  XReparentWindow(dpy, client_window, root, attrs.x, attrs.y);
  XSync(dpy, False);
  if (last_x_error_serial() != error_before) {
    return false;
  }
  Window root_return = None;
  Window parent_return = None;
  Window* children_after = nullptr;
  unsigned int child_count_after = 0;
  if (XQueryTree(dpy, client_window, &root_return, &parent_return,
                 &children_after, &child_count_after) == 0) {
    return false;
  }
  if (children_after != nullptr) {
    XFree(children_after);
  }
  if (parent_return != root) {
    return false;
  }
  XMapWindow(dpy, client_window);
  XSync(dpy, False);
  return true;
}

WindowGeometry get_window_geometry(DisplayConnection& display, Window window) {
  Display* dpy = display.display();
  WindowGeometry result;
  XWindowAttributes attrs;
  // XGetWindowAttributes returns nonzero on success; 0 on failure.
  if (XGetWindowAttributes(dpy, window, &attrs) == 0) {
    return result;
  }
  result.x = attrs.x;
  result.y = attrs.y;
  result.width = attrs.width;
  result.height = attrs.height;
  return result;
}

}  // namespace loom::x11
