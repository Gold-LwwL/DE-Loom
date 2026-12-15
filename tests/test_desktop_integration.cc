// P0-F / P0-A / P0-C integration tests for the Loom desktop runtime.
// Requires a running X11 display; SKIPs cleanly when no DISPLAY is available.
//
// Covers: main window creation, layout container creation/sync/destroy,
// fullscreen state, layout region adjustment with container sync, central
// container sizing sync, and embedded-target resource cleanup after layout
// destruction (P0-A window lifecycle, P0-B layout sync, P0-C target cleanup).

#include "loom/desktop/config.h"
#include "loom/desktop/desktop.h"

#include <X11/Xlib.h>

#include <cstdio>
#include <string>

namespace {

bool has_display() {
  const char* display = std::getenv("DISPLAY");
  return display != nullptr && display[0] != '\0';
}

}  // namespace

int main() {
  if (!has_display()) {
    std::printf("test_desktop_integration: SKIP (no DISPLAY)\n");
    return 0;
  }
  // Resource IDs are per X client connection, so container queries must use
  // the desktop's own DisplayConnection rather than opening a second client.

  int rc = 0;

  // --- Main window creation + layout containers (P0-A/P0-B).
  {
    loom::desktop::DesktopConfig config;
    config.display_name = "loom-phase1-integration";
    config.log_dir = "/tmp/loom-phase1-integration-test";
    loom::desktop::LoomDesktop desktop(config);
    desktop.create_layout();
    Display* dpy = desktop.display_conn()->display();

    bool ok = true;
    for (int i = 0; i < 5; ++i) {
      if (desktop.container(i).window == None) {
        std::printf("test_desktop_integration: missing container %s\n",
                    desktop.container(i).name.c_str());
        ok = false;
      }
    }
    const auto& central = desktop.container(2);
    if (central.w <= 0 || central.h <= 0) {
      std::printf("test_desktop_integration: central container has no size\n");
      ok = false;
    }
    // Central region automatically takes the remaining space (P0-B req 6).
    if (central.w < 100 || central.h < 100) {
      std::printf("test_desktop_integration: central container too small\n");
      ok = false;
    }
    const auto geometry = desktop.main_window_geometry();
    if (geometry.width <= 0 || geometry.height <= 0) {
      std::printf("test_desktop_integration: main window has no size\n");
      ok = false;
    }
    if (!desktop.fullscreen_state().empty()) {
      std::printf("test_desktop_integration: fullscreen state OK: %s\n",
                  desktop.fullscreen_state().c_str());
    }
    desktop.apply_fullscreen_mode();
    const std::string fullscreen_state = desktop.fullscreen_state();
    if (fullscreen_state.find("active=true") == std::string::npos) {
      std::printf("test_desktop_integration: fullscreen state not active\n");
      ok = false;
    }
    // Region geometry stays within main window bounds (P0-B req 7).
    for (int i = 0; i < 5; ++i) {
      const auto& c = desktop.container(i);
      if (!c.window || !c.w || !c.h) continue;
      XWindowAttributes attrs;
      if (XGetWindowAttributes(dpy, c.window, &attrs) == 0) {
        std::printf("test_desktop_integration: container %s geometry query failed\n",
                    c.name.c_str());
        ok = false;
        break;
      }
      const bool in_bounds =
          attrs.x >= 0 && attrs.y >= 0 && attrs.x + attrs.width <= geometry.width &&
          attrs.y + attrs.height <= geometry.height;
      if (!in_bounds) {
        std::printf("test_desktop_integration: container %s out of bounds\n",
                    c.name.c_str());
        ok = false;
      }
    }

    // Region size adjustment + container sync (P0-B req 3/4/6).
    // Right/context is 280 wide by default; growing it to 360 must shrink
    // central (140 would clamp at the minimum and intentionally not change).
    const int central_w_before = central.w;
    const int central_h_before = central.h;
    const bool adjust_ok = desktop.adjust_layout_region("context", 360);
    if (!adjust_ok) {
      std::printf("test_desktop_integration: region adjust failed\n");
      ok = false;
    }
    desktop.sync_layout_children();
    const auto& central2 = desktop.container(2);
    if (central2.w == central_w_before && central2.h == central_h_before) {
      std::printf("test_desktop_integration: central container did not change after region adjust\n");
      ok = false;
    }

    // Embedded target cleanup: destroyed containers must clear tracked targets
    // so no stale X11 resource is reused (P0-C req 10).
    desktop.set_embedded_target(0x1234);
    desktop.destroy_layout_containers();
    if (!desktop.embedded_targets().empty()) {
      std::printf("test_desktop_integration: embedded targets not cleared after destroy\n");
      ok = false;
    }
    for (int i = 0; i < 5; ++i) {
      if (desktop.container(i).window != None) {
        std::printf("test_desktop_integration: container not destroyed\n");
        ok = false;
        break;
      }
    }

    std::printf("test_desktop_integration: main window/layout/fullscreen: %s\n",
                ok ? "PASS" : "FAIL");
    rc |= ok ? 0 : 1;
  }

  return rc;
}
