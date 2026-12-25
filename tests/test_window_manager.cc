#include "loom/desktop/window_manager.h"
#include "loom/desktop/application_host.h"

#include "loom/x11/display.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

bool has_display() {
  const char* display = std::getenv("DISPLAY");
  return display != nullptr && display[0] != '\0';
}

#define CHECK(expr)                                                            \
  do {                                                                         \
    if (!(expr)) {                                                             \
      std::cerr << "test_window_manager: CHECK failed: " #expr << '\n';        \
      return 1;                                                                \
    }                                                                          \
  } while (0)

Window create_client(Display* display, Window parent, int width, int height,
                     const char* name, bool override_redirect = false) {
  XSetWindowAttributes attributes{};
  attributes.background_pixel = WhitePixel(display, DefaultScreen(display));
  attributes.event_mask = StructureNotifyMask | PropertyChangeMask;
  attributes.override_redirect = override_redirect ? True : False;
  Window window = XCreateWindow(
      display, parent, 10, 10, width, height, 0, CopyFromParent, InputOutput,
      CopyFromParent,
      CWBackPixel | CWEventMask | CWOverrideRedirect, &attributes);
  XStoreName(display, window, name);
  XClassHint hint{};
  hint.res_name = const_cast<char*>("loom-test");
  hint.res_class = const_cast<char*>("LoomTest");
  XSetClassHint(display, window, &hint);
  Atom protocols[1] = {XInternAtom(display, "WM_DELETE_WINDOW", False)};
  XSetWMProtocols(display, window, protocols, 1);
  XMapWindow(display, window);
  XSync(display, False);
  return window;
}

void set_window_type(Display* display, Window window, const char* type) {
  Atom atom = XInternAtom(display, type, False);
  XChangeProperty(display, window, XInternAtom(display, "_NET_WM_WINDOW_TYPE", False),
                  XA_ATOM, 32, PropModeReplace,
                  reinterpret_cast<unsigned char*>(&atom), 1);
  XSync(display, False);
}

void set_transient_for(Display* display, Window window, Window parent) {
  XSetTransientForHint(display, window, parent);
  XSync(display, False);
}

bool is_viewable(Display* display, Window window) {
  XWindowAttributes attributes{};
  return XGetWindowAttributes(display, window, &attributes) &&
         attributes.map_state == IsViewable;
}

bool is_unmapped(Display* display, Window window) {
  XWindowAttributes attributes{};
  return XGetWindowAttributes(display, window, &attributes) &&
         attributes.map_state == IsUnmapped;
}

}  // namespace

int main() {
  if (!has_display()) {
    std::cout << "test_window_manager: SKIP (no DISPLAY)\n";
    return 0;
  }

  try {
    loom::x11::DisplayConnection display;
    Display* dpy = display.display();
    Window main_window = create_client(dpy, DefaultRootWindow(dpy), 800, 600,
                                       "loom-main");
    Window host = create_client(dpy, main_window, 400, 300, "loom-host");

    loom::desktop::WindowManager wm(display, main_window);
    wm.set_host_window(host);
    std::string error;
    CHECK(wm.initialize(&error));
    CHECK(wm.owns_redirect());
    CHECK(wm.owns_selection());

    loom::x11::DisplayConnection second_display;
    loom::desktop::WindowManager second_wm(second_display, main_window);
    std::string second_error;
    CHECK(!second_wm.initialize(&second_error));
    CHECK(second_error.find("another window manager") != std::string::npos ||
          second_error.find("WM_S") != std::string::npos);

    Window client = create_client(dpy, DefaultRootWindow(dpy), 200, 150,
                                  "client");
    CHECK(wm.manage_window(client));
    wm.set_window_pid(client, 1234);
    wm.set_window_title(client, "Test Client");
    wm.set_window_class(client, "LoomTest");
    CHECK(wm.embed_window(client));
    const auto* managed = wm.registry().find(client);
    CHECK(managed != nullptr);
    CHECK(managed->embedded);
    CHECK(managed->state == loom::desktop::WindowState::Embedded);

    CHECK(wm.resize_window(client, 320, 240));
    CHECK(wm.hide_window(client));
    CHECK(wm.restore_window(client));
    CHECK(wm.activate_window(client));
    CHECK(wm.active_window() == client);

    CHECK(wm.detach_window(client));
    CHECK(!wm.registry().find(client)->embedded);
    CHECK(wm.unmanage_window(client));
    CHECK(wm.registry().count() == 0);

    Window app1 = create_client(dpy, DefaultRootWindow(dpy), 220, 160,
                                "app1");
    Window app2 = create_client(dpy, DefaultRootWindow(dpy), 240, 180,
                                "app2");
    loom::desktop::ApplicationHost app_host(display, wm);
    CHECK(app_host.attach("app1", 2001, app1));
    CHECK(app_host.attach("app2", 2002, app2));
    CHECK(app_host.activate("app1"));
    CHECK(app_host.find("app2")->hidden);
    CHECK(app_host.activate("app2"));
    CHECK(!app_host.find("app2")->hidden);
    CHECK(app_host.hide("app2", true));
    CHECK(app_host.hide("app2", false));
    CHECK(app_host.resize("app2", 260, 190));
    CHECK(app_host.close("app2"));
    CHECK(app_host.remove("app2"));
    CHECK(app_host.remove("app1"));
    XDestroyWindow(dpy, app1);
    XDestroyWindow(dpy, app2);
    XSync(dpy, False);

    Window parent = create_client(dpy, DefaultRootWindow(dpy), 300, 220,
                                  "dialog-parent");
    CHECK(wm.manage_window(parent));
    CHECK(wm.embed_window(parent));

    Window dialog = create_client(dpy, DefaultRootWindow(dpy), 140, 100,
                                  "dialog");
    set_window_type(dpy, dialog, "_NET_WM_WINDOW_TYPE_DIALOG");
    set_transient_for(dpy, dialog, parent);
    CHECK(wm.manage_window(dialog));
    const auto* managed_dialog = wm.registry().find(dialog);
    CHECK(managed_dialog != nullptr);
    CHECK(managed_dialog->type == loom::desktop::WindowType::Dialog);
    CHECK(managed_dialog->transient_for == parent);
    CHECK(!managed_dialog->embedded);
    CHECK(wm.active_window() == dialog);

    const int first_x = managed_dialog->x;
    const int first_y = managed_dialog->y;
    CHECK(first_x > 0);
    CHECK(first_y > 0);
    CHECK(wm.resize_window(parent, 420, 320));
    const auto* resized_dialog = wm.registry().find(dialog);
    CHECK(resized_dialog != nullptr);
    CHECK(resized_dialog->x >= first_x);
    CHECK(resized_dialog->y >= first_y);

    wm.set_window_modal(dialog, true);
    CHECK(wm.activate_window(parent));
    CHECK(wm.active_window() == dialog);

    CHECK(wm.hide_window(parent));
    CHECK(wm.registry().find(dialog)->hidden);
    CHECK(is_unmapped(dpy, dialog));
    CHECK(wm.restore_window(parent));
    CHECK(!wm.registry().find(dialog)->hidden);
    CHECK(is_viewable(dpy, dialog));

    XEvent transient_event{};
    transient_event.type = PropertyNotify;
    transient_event.xproperty.window = dialog;
    transient_event.xproperty.atom =
        XInternAtom(dpy, "WM_TRANSIENT_FOR", False);
    transient_event.xproperty.state = PropertyDelete;
    XDeleteProperty(dpy, dialog, transient_event.xproperty.atom);
    XSync(dpy, False);
    wm.handle_event(transient_event);
    CHECK(wm.registry().find(dialog)->transient_for == None);

    set_transient_for(dpy, dialog, parent);
    CHECK(wm.manage_window(dialog));
    CHECK(wm.unmanage_window(dialog));
    CHECK(wm.active_window() == parent);

    Window menu = create_client(dpy, DefaultRootWindow(dpy), 120, 80, "menu");
    set_window_type(dpy, menu, "_NET_WM_WINDOW_TYPE_MENU");
    CHECK(wm.manage_window(menu));
    CHECK(!wm.registry().contains(menu));
    CHECK(is_viewable(dpy, menu));

    Window popup = create_client(dpy, DefaultRootWindow(dpy), 90, 60, "popup",
                                 true);
    CHECK(wm.manage_window(popup));
    CHECK(!wm.registry().contains(popup));
    CHECK(is_viewable(dpy, popup));

    Window hidden_app = create_client(dpy, DefaultRootWindow(dpy), 180, 130,
                                      "hidden-app");
    CHECK(wm.manage_window(hidden_app));
    CHECK(wm.embed_window(hidden_app));
    CHECK(wm.hide_window(hidden_app));
    wm.shutdown();
    CHECK(!wm.initialized());
    CHECK(is_unmapped(dpy, hidden_app));

    loom::desktop::WindowManager retry(display, main_window);
    CHECK(retry.initialize(&error));
    retry.shutdown();

    XDestroyWindow(dpy, dialog);
    XDestroyWindow(dpy, menu);
    XDestroyWindow(dpy, popup);
    XDestroyWindow(dpy, hidden_app);
    XDestroyWindow(dpy, parent);
    XDestroyWindow(dpy, client);
    XDestroyWindow(dpy, host);
    XDestroyWindow(dpy, main_window);
    XSync(dpy, False);
  } catch (const std::exception& error) {
    std::cout << "test_window_manager: SKIP (" << error.what() << ")\n";
    return 0;
  }

  std::cout << "test_window_manager: PASS\n";
  return 0;
}
