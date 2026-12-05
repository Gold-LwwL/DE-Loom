#include "loom/x11/window.h"

#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <cstdio>
#include <stdexcept>

namespace loom::x11 {

BasicWindow::BasicWindow(DisplayConnection& display, int width, int height,
                         const std::string& title, bool override_redirect)
    : display_(display) {
  Display* dpy = display_.display();
  int screen = display_.screen();

  XSetWindowAttributes attrs = {};
  attrs.background_pixel = BlackPixel(dpy, screen);
  attrs.event_mask = ExposureMask | StructureNotifyMask | KeyPressMask;
  if (override_redirect) {
    // Pointer-control-only fullscreen mapping: the window covers the whole
    // screen (work area) and inherits no pointer, children are normal.
    attrs.override_redirect = True;
  }

  window_ = XCreateWindow(dpy, DefaultRootWindow(dpy), 0, 0, width, height, 0,
                          CopyFromParent, InputOutput, CopyFromParent,
                          CWEventMask | CWBackPixel | CWOverrideRedirect, &attrs);
  if (window_ == None) {
    std::fprintf(stderr, "loom-x11: XCreateWindow failed\n");
    throw std::runtime_error("XCreateWindow failed");
  }

  XStoreName(dpy, window_, title.c_str());

  Atom delete_atom = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
  XSetWMProtocols(dpy, window_, &delete_atom, 1);

  XMapWindow(dpy, window_);
  XSync(dpy, False);
}

BasicWindow::~BasicWindow() {
  Display* dpy = display_.display();
  if (window_ != None) {
    XDestroyWindow(dpy, window_);
  }
  window_ = None;
}

void BasicWindow::handle_event(Display*, XEvent& event) {
  switch (event.type) {
    case Expose:
      ++expose_count_;
      break;
    case KeyPress:
      ++key_count_;
      break;
    case ConfigureNotify:
      ++configure_count_;
      break;
    default:
      break;
  }
}

bool BasicWindow::pump() {
  Display* dpy = display_.display();
  while (XPending(dpy) > 0) {
    XEvent event;
    XNextEvent(dpy, &event);
    handle_event(dpy, event);
    if (event.type == DestroyNotify) {
      window_ = None;
      return false;
    }
  }
  return true;
}

}  // namespace loom::x11
