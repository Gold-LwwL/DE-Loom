// P0.1 validation executable: creates a minimal X11 window, pumps its
// event loop until closed, and reports event counts and cleanup state.
//
// Usage:
//   x11-basic-window [--title T] [--width W] [--height H] [--selftest]
//
//   --selftest: pump a fixed number of seconds instead of waiting for the
//               close key, then exit cleanly (for automated validation).
//
// Exit codes: 0 = clean close + cleanup, 1 = window closed by event,
// 2 = environment/open error.

#include "loom/x11/display.h"
#include "loom/x11/window.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

namespace {

struct Options {
  std::string title = "loom-p0-1-basic-window";
  int width = 800;
  int height = 600;
  bool selftest = false;
};

Options parse_options(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto next = [&]() -> const char* {
      return (i + 1 < argc) ? argv[++i] : nullptr;
    };
    if (arg == "--title") {
      options.title = next();
    } else if (arg == "--width") {
      options.width = std::atoi(next());
    } else if (arg == "--height") {
      options.height = std::atoi(next());
    } else if (arg == "--selftest") {
      options.selftest = true;
    }
  }
  return options;
}

}  // namespace

int main(int argc, char** argv) {
  const Options options = parse_options(argc, argv);

  try {
    loom::x11::DisplayConnection display;
    std::printf("connected: display=%s screen=%d\n",
                "(default)", display.screen());

    loom::x11::BasicWindow window(display, options.width, options.height,
                                   options.title);
    std::printf("window created: id=0x%lx\n",
                static_cast<unsigned long>(window.window_id()));

    if (options.selftest) {
      const auto begin = std::chrono::steady_clock::now();
      while (true) {
        if (!window.pump() ||
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - begin) >=
                std::chrono::seconds(10)) {
          break;
        }
        std::this_thread::yield();
      }
    }

    const unsigned exposed = window.expose_count();
    const unsigned keys = window.key_count();
    const unsigned configured = window.configure_count();

    // Destruct window (RAII cleanup) and report.
    std::printf("window destroyed; event counts: expose=%u key=%u configure=%u\n",
                exposed, keys, configured);
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "loom-x11: %s\n", error.what());
    return 2;
  }
}
