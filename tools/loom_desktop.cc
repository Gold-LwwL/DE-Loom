// P1: Loom desktop entry point. Boots the session via SessionBootstrap and
// keeps the main window event loop until it is closed.
//
// Usage:
//   loom-desktop [--config <path>] [--close-after-ms <ms>] [--dump-desktop]
//
// --dump-desktop: create the desktop and print diagnostic evidence (main
// window geometry, X11 window attributes, EWMH WM capability state,
// fullscreen state and monitor outputs) then exit cleanly.
//
// Environment: LOOM_DISPLAY / LOOM_LOG_DIR / LOOM_LOG_LEVEL (or config file)
// configure the session. Default mode closes the desktop when closed.

#include "loom/desktop/bootstrap.h"
#include "loom/x11/embedding.h"
#include "loom/desktop/config.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

struct Options {
  std::string config;
  int close_after_ms = 0;
  bool dump_desktop = false;
};

Options parse_options(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--config") {
      options.config = argv[++i];
    } else if (arg == "--close-after-ms") {
      options.close_after_ms = std::atoi(argv[++i]);
    } else if (arg == "--dump-desktop") {
      options.dump_desktop = true;
    } else if (arg == "--help") {
      std::printf("loom-desktop: session bootstrap entry (P1).\n");
      std::printf("  --config <path>        config file (default ~/.loom/config)\n");
      std::printf("  --close-after-ms <ms>  validate runs: close after N ms\n");
      return options;
    }
  }
  return options;
}

}  // namespace

int main(int argc, char** argv) {
  const Options options = parse_options(argc, argv);

  loom::desktop::DesktopConfig config;
  {
    loom::desktop::ConfigLoader loader(options.config);
    if (loader.load()) {
      config = loader.config();
    }
  }

  // Exit code from bootstrap: 0 clean close, 1 closed by event, 2 setup error.
  if (options.dump_desktop) {
    // Diagnostic evidence: full desktop state, no pump loop.
    loom::desktop::LoomDesktop desktop(config);
    desktop.create_layout();
    loom::x11::WindowDiscoverer discoverer(*desktop.display_conn());
    const auto wm = desktop.wm_info();
    const auto geo = desktop.main_window_geometry();
    std::printf("loom dump:\n");
    std::printf("  title=%s\n", desktop.title().c_str());
    std::printf("  main window geometry=%ux%u+%d+%d\n",
                static_cast<unsigned long>(geo.width),
                static_cast<unsigned long>(geo.height), geo.x, geo.y);
    std::printf("  main window x=x=%d y=%d w=%d h=%d\n",
                geo.x, geo.y, geo.width, geo.height);
    std::printf("  wm ewmh=%d wm_cm=%d wm_action=%d wm_exit=%d supports_wm=%d\n",
                static_cast<int>(wm.ewmh_supported()),
                static_cast<int>(wm.wm_cm_supported()),
                static_cast<int>(wm.wm_action_supported()),
                static_cast<int>(wm.wm_exit_supported()),
                static_cast<int>(wm.supports_window_management()));
    std::printf("  fullscreen state: %s\n", desktop.fullscreen_state().c_str());
    for (int i = 0; i < 5; ++i) {
      const auto& c = desktop.container(i);
      std::printf("  container %s window=0x%lx w=%d h=%d\n",
                  c.name.c_str(), static_cast<unsigned long>(c.window), c.w, c.h);
    }
    for (const auto& out : desktop.monitor_outputs()) {
      std::printf("  monitor %s %dx%d+%d+%d primary=%d\n",
                  out.name.c_str(), out.w, out.h, out.x, out.y, out.primary ? 1 : 0);
    }
    return 0;
  }

  return loom::desktop::SessionBootstrap::run(config, options.close_after_ms);
}
