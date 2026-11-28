// P1: Loom desktop entry point. Boots the session via SessionBootstrap and
// keeps the main window event loop until it is closed.
//
// Usage:
//   loom-desktop [--config <path>]
//
// Environment: LOOM_DISPLAY / LOOM_LOG_DIR / LOOM_LOG_LEVEL (or config file)
// configure the session. Default mode closes the desktop when closed.

#include "loom/desktop/bootstrap.h"
#include "loom/desktop/config.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

struct Options {
  std::string config;
  int close_after_ms = 0;
};

Options parse_options(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--config") {
      options.config = argv[++i];
    } else if (arg == "--close-after-ms") {
      options.close_after_ms = std::atoi(argv[++i]);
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
  return loom::desktop::SessionBootstrap::run(config, options.close_after_ms);
}
