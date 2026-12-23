#include "loom/x11/embedding.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

namespace {

bool has_display() {
  const char* display = std::getenv("DISPLAY");
  return display != nullptr && display[0] != '\0';
}

void set_utf8_name(Display* dpy, Window window, const std::string& name) {
  Atom utf8 = XInternAtom(dpy, "UTF8_STRING", False);
  Atom net_wm_name = XInternAtom(dpy, "_NET_WM_NAME", False);
  XChangeProperty(dpy, window, net_wm_name, utf8, 8, PropModeReplace,
                  reinterpret_cast<const unsigned char*>(name.data()),
                  static_cast<int>(name.size()));
}

void set_wm_class(Display* dpy, Window window) {
  const char data[] = "instance\0class";
  XChangeProperty(dpy, window, XA_WM_CLASS, XA_STRING, 8, PropModeReplace,
                  reinterpret_cast<const unsigned char*>(data),
                  static_cast<int>(sizeof(data)));
}

bool parent_is(Display* dpy, Window window, Window expected) {
  Window root = None;
  Window parent = None;
  Window* children = nullptr;
  unsigned int count = 0;
  if (XQueryTree(dpy, window, &root, &parent, &children, &count) == 0) {
    return false;
  }
  if (children != nullptr) {
    XFree(children);
  }
  return parent == expected;
}

}  // namespace

int main() {
  if (!has_display()) {
    std::cout << "test_x11_embedding: SKIP (no DISPLAY)\n";
    return 0;
  }

  Display* dpy = XOpenDisplay(nullptr);
  if (dpy == nullptr) {
    std::cout << "test_x11_embedding: SKIP (cannot open DISPLAY)\n";
    return 0;
  }

  loom::x11::DisplayConnection display;
  loom::x11::ReparentEngine engine(display);
  const Window root = DefaultRootWindow(dpy);

  XSetWindowAttributes attrs = {};
  attrs.override_redirect = False;
  const Window host = XCreateWindow(dpy, root, 0, 0, 320, 240, 0,
                                    CopyFromParent, InputOutput, CopyFromParent,
                                    CWOverrideRedirect, &attrs);
  const Window client = XCreateWindow(dpy, root, 0, 0, 160, 120, 0,
                                      CopyFromParent, InputOutput, CopyFromParent,
                                      CWOverrideRedirect, &attrs);
  attrs.override_redirect = True;
  const Window popup = XCreateWindow(dpy, root, 0, 0, 80, 40, 0,
                                     CopyFromParent, InputOutput, CopyFromParent,
                                     CWOverrideRedirect, &attrs);

  set_utf8_name(dpy, client, "Real Title");
  set_wm_class(dpy, client);
  XMapWindow(dpy, host);
  XMapWindow(dpy, client);
  XMapWindow(dpy, popup);
  XSync(dpy, False);

  const auto windows = loom::x11::WindowDiscoverer(display).discover();
  const loom::x11::WindowInfo* found = nullptr;
  const loom::x11::WindowInfo* popup_info = nullptr;
  for (const auto& info : windows) {
    if (info.window == client) {
      found = &info;
    }
    if (info.window == popup) {
      popup_info = &info;
    }
  }

  int rc = 0;
  if (found == nullptr) {
    std::cerr << "test_x11_embedding: client window not discovered\n";
    rc = 1;
  } else if (found->name != "Real Title") {
    std::cerr << "test_x11_embedding: title came from WM_CLASS or was empty\n";
    rc = 1;
  } else if (found->wm_class.find("instance") == std::string::npos) {
    std::cerr << "test_x11_embedding: WM_CLASS not preserved\n";
    rc = 1;
  } else if (found->override_redirect) {
    std::cerr << "test_x11_embedding: normal window marked override-redirect\n";
    rc = 1;
  }

  if (popup_info == nullptr || !popup_info->override_redirect) {
    std::cerr << "test_x11_embedding: override-redirect window not detected\n";
    rc = 1;
  }

  if (!engine.attach(host, client, 0, 0, 160, 120)) {
    std::cerr << "test_x11_embedding: normal attach failed\n";
    rc = 1;
  } else if (!parent_is(dpy, client, host)) {
    std::cerr << "test_x11_embedding: client parent is not host\n";
    rc = 1;
  }

  if (engine.attach(host, popup, 0, 0, 80, 40)) {
    std::cerr << "test_x11_embedding: override-redirect window was reparented\n";
    rc = 1;
  }

  if (!engine.detach(client, 0, 0, 160, 120)) {
    std::cerr << "test_x11_embedding: detach failed\n";
    rc = 1;
  } else if (!parent_is(dpy, client, root)) {
    std::cerr << "test_x11_embedding: client parent is not root after detach\n";
    rc = 1;
  }

  XDestroyWindow(dpy, popup);
  XDestroyWindow(dpy, client);
  XDestroyWindow(dpy, host);
  XSync(dpy, False);
  XCloseDisplay(dpy);

  if (rc == 0) {
    std::cout << "test_x11_embedding: PASS\n";
  }
  return rc;
}
