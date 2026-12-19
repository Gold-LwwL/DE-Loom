#include "loom/desktop/bootstrap.h"

#include "loom/desktop/input_method.h"

#include "loom/object/object_store.h"
#include "loom/object/scanner.h"
#include "loom/task/task_store.h"

#include <X11/Xutil.h>

#include <filesystem>
#include <chrono>
#include <cstdio>
#include <string>

#include <system_error>
#include <sys/stat.h>
#include <unistd.h>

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

// Best-effort project source directory derived from the running binary
// (<project>/build/tools/loom-desktop). Unlike getcwd(), this is stable when
// startx launches the desktop from an unrelated working directory (for example
// /tmp).
std::string bundled_project_source() {
  char exe[4096];
  const ssize_t length = ::readlink("/proc/self/exe", exe, sizeof(exe) - 1);
  if (length <= 0) {
    return std::string();
  }
  exe[length] = '\0';
  const std::filesystem::path binary(exe);
  const std::filesystem::path project =
      binary.parent_path().parent_path().parent_path();
  const std::filesystem::path source = project / "src";
  if (!source.empty() && ::access(source.c_str(), X_OK) == 0) {
    return source.string();
  }
  return std::string();
}

}  // namespace

int SessionBootstrap::run(const DesktopConfig& config, int close_after_ms) {
  // Resolve log dir.
  std::string log_dir = config.log_dir.empty()
                            ? std::string("~/.loom")
                            : expand_tilde(config.log_dir);
  std::string log_dir_expanded = expand_tilde(log_dir);
  std::string log_file = log_dir_expanded + "/loom.log";

  const char* profile_env = std::getenv("LOOM_PROFILE");
  const std::string profile_path =
      profile_env != nullptr && profile_env[0] != '\0'
          ? expand_tilde(profile_env)
          : log_dir_expanded + "/profile.conf";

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
  loom::object::ObjectStore objects;
  loom::task::TaskStore tasks;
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
  // Desktop regions read the same object/task stores; failures degrade to
  // empty panels instead of blocking the session.
  if (!objects.open(store_dir + "/loom-objects.db")) {
    logging.warn("object store open failed; navigation stays empty");
  }
  if (!tasks.open(store_dir + "/loom-tasks.db")) {
    logging.warn("task store open failed; timeline shows events only");
  } else {
    tasks.set_event_sink([&events](const std::string& type,
                                   const std::string& payload) {
      loom::platform::EventEnvelope envelope;
      const auto now_ms =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count();
      envelope.event_id = "task-" + type + "-" + std::to_string(now_ms);
      envelope.event_type = "task." + type;
      envelope.schema_version = 1;
      envelope.occurred_at_ms = now_ms;
      envelope.observed_at_ms = now_ms;
      envelope.source_id = "loom-task";
      envelope.payload = payload;
      events.add_event(envelope);
    });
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
    // Desktop profile (theme/speed/scan_root) is applied once here; later
    // changes are written back to this file by command mode.
    desktop.set_profile_path(profile_path);
    std::string scan_root = [&]() -> std::string {
      const char* env = std::getenv("LOOM_SCAN_ROOT");
      if (env != nullptr && env[0] != '\0') {
        return std::string(env);
      }
      if (!desktop.workspace_root().empty()) {
        return desktop.workspace_root();
      }
      const std::string bundled = bundled_project_source();
      if (!bundled.empty()) {
        return bundled;
      }
      char cwd[4096];
      if (::getcwd(cwd, sizeof(cwd)) == nullptr) {
        return std::string();
      }
      std::string root(cwd);
      root += "/src";
      if (::access(root.c_str(), X_OK) != 0) {
        root = cwd;
      }
      return root;
    }();
    if (!scan_root.empty() && ::access(scan_root.c_str(), X_OK) == 0) {
      loom::object::ScanOptions options;
      options.max_entries = 4000;
      loom::object::Scanner scanner(options);
      const loom::object::ScanReport report = scanner.scan(scan_root, "fs:");
      std::vector<loom::object::Object> scanned = report.objects;
      std::vector<loom::object::ScanError> errors = report.errors;
      std::vector<std::string> notes = report.notes;
      objects.apply_objects(scanned, errors, notes);
      logging.info("workspace scan " + scan_root + ": objects=" +
                   std::to_string(scanned.size()) + " errors=" +
                   std::to_string(errors.size()));
    }
    // ADR-0008: the timeline region reads the same SQLite event store that
    // the rest of the session uses; the desktop never owns it.
    desktop.set_event_store(&events);
    desktop.set_content_stores(&objects, &tasks);
    desktop.set_workspace_root(scan_root);
    desktop.create_layout();
    desktop.init_graphics();
    // Restore the user's chosen central application (profile `central_app`);
    // no app is embedded when the profile has none.
    desktop.embed_central_application();

    // Record a real startup fact so the timeline view has an initial event.
    {
      loom::platform::EventEnvelope started;
      const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::system_clock::now().time_since_epoch())
                              .count();
      started.event_id = "loom-desktop-start-" + std::to_string(now_ms);
      started.event_type = "loom.desktop.started";
      started.schema_version = 1;
      started.occurred_at_ms = now_ms;
      started.observed_at_ms = now_ms;
      started.source_id = "loom-desktop";
      started.payload = "{}";
      if (events.add_event(started)) {
        logging.info("event store: desktop start recorded");
      } else {
        logging.warn("event store: failed to record desktop start");
      }
    }

    bool closed = desktop.pump_until_close(close_after_ms);

    // Safe teardown: terminate only processes Loom launched itself.
    int cleaned = desktop.embedding_policy().cleanup_own();
    logging.info("shutdown: cleaned_own_processes=" + std::to_string(cleaned));
    if (closed) {
      logging.info("frame stats: " + std::string(desktop.frame_stats_summary()));
    }
    events.close();
    questions.close();
    objects.close();
    tasks.close();
    logging.info("clean exit" + std::string(closed ? "" : " (error)"));
    return closed ? 0 : 1;
  } catch (const std::exception& error) {
    logging.error(std::string("bootstrap exception: ") + error.what());
    events.close();
    questions.close();
    objects.close();
    tasks.close();
    return 2;
  }
}

}  // namespace loom::desktop
