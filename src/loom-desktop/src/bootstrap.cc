#include "loom/desktop/bootstrap.h"

#include "loom/desktop/input_method.h"

#include <X11/Xutil.h>

#include <filesystem>
#include <cstdio>
#include <string>

#include <system_error>
#include <sys/stat.h>

namespace loom::desktop {

namespace {

std::string home_dir() {
  const char* home = std::getenv("HOME");
  return home != nullptr && home[0] != '\0' ? std::string(home) : std::string("~");
}

std::string expand_tilde(const std::string& path) {
  if (path.rfind("~", 0) == 0) {
    return home_dir() + path.substr(1);
  }
  return path;
}

}  // namespace

int SessionBootstrap::run(const DesktopConfig& config, int close_after_ms) {
  // Resolve log dir.
  std::string log_dir = config.log_dir.empty()
                            ? std::string("~/.loom")
                            : expand_tilde(config.log_dir);
  std::string log_dir_expanded = expand_tilde(log_dir);
  std::string log_file = log_dir_expanded + "/loom.log";

  Logging logging(log_file, "loom-boot");

  // Config file (used by tests/diagnostics; loader tolerates missing file).
  ConfigLoader loader(config.config_file);
  if (!loader.load()) {
    logging.error("config load failed: " + config.config_file);
  }

  // Input method environment (Fcitx5) preparation for launched apps.
  const InputMethodStatus im = InputMethod::prepare_environment();
  logging.info("input method: " + im.summary);

  // SQLite stores (events + questions). Failure is fatal per P1 acceptance
  // (persistence must exist for diagnostics/recovery).
  loom::platform::EventStore events;
  loom::platform::QuestionStore questions;
  std::string store_dir = log_dir + "/state";
  store_dir = expand_tilde(store_dir);
  // Create the storage directory if needed; existing paths (file, dir) are
  // tolerated by create_directories.
  std::error_code ec;
  std::filesystem::create_directories(store_dir, ec);
  if (ec) {
    logging.warn(std::string("cannot create storage dir ") + store_dir + ": " + ec.message());
  }
  if (!events.open(store_dir + "/loom-events.db")) {
    logging.error("event store open failed");
    return 2;
  }
  if (!questions.open(store_dir + "/loom-questions.db")) {
    logging.error("question store open failed");
    events.close();
    return 2;
  }

  // Font check: verify the X font server is reachable with a standard font.
  // Full rendering stays in P2; this guards the font infrastructure.
  try {
    loom::x11::DisplayConnection display;
    Display* dpy = display.display();
    const Font font = XLoadFont(dpy, "fixed");
    if (font != 0) {
      logging.info("font infrastructure OK (X font 'fixed' loaded)");
    } else {
      logging.warn("X font 'fixed' not available on this server");
    }

    LoomDesktop desktop(config, &logging);
    desktop.create_layout();
    desktop.init_graphics();
    desktop.embed_xterm();

    bool closed = desktop.pump_until_close(close_after_ms);

    // Safe teardown: terminate only processes Loom launched itself.
    int cleaned = desktop.embedding_policy().cleanup_own();
    logging.info("shutdown: cleaned_own_processes=" + std::to_string(cleaned));
    if (closed) {
      logging.info("frame stats: " + std::string(desktop.frame_stats_summary()));
    }
    events.close();
    questions.close();
    logging.info("clean exit" + std::string(closed ? "" : " (error)"));
    return closed ? 0 : 1;
  } catch (const std::exception& error) {
    logging.error(std::string("bootstrap exception: ") + error.what());
    events.close();
    questions.close();
    return 2;
  }
}

}  // namespace loom::desktop
