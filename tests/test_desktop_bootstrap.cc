// P0-F tests for the Desktop Runtime Bootstrap (P0-D): bootstrap
// initialization and clean close (SessionBootstrap::run). Requires an X
// display for the desktop session; SKIPs cleanly when no DISPLAY is
// available (same pattern as other desktop integration tests).

#include "loom/desktop/bootstrap.h"

#include <cstdio>
#include <filesystem>
#include <string>

namespace {

bool has_display() {
  const char* display = std::getenv("DISPLAY");
  return display != nullptr && display[0] != '\0';
}

}  // namespace

int main() {
  if (!has_display()) {
    std::printf("test_desktop_bootstrap: SKIP (no DISPLAY)\n");
    return 0;
  }

  // Hermetic bootstrap: store dir under /tmp so the test never writes to the
  // user's real state directory.
  const std::string store_dir = "/tmp/loom-phase1-bootstrap-test";
  loom::desktop::DesktopConfig config;
  config.display_name = "loom-phase1-bootstrap";
  config.log_dir = store_dir;

  const int rc = loom::desktop::SessionBootstrap::run(config, 1500);

  bool ok = rc == 0;
  if (!ok) {
    std::printf("test_desktop_bootstrap: run returned %d (expected 0)\n", rc);
  }
  // Clean close must create the persistence state dirs (bootstrap init).
  const std::filesystem::path state_path =
      std::filesystem::path(store_dir) / "state";
  const bool state_dir = std::filesystem::exists(state_path / "loom-events.db");
  if (!state_dir) {
    std::printf("test_desktop_bootstrap: state dir not created after run\n");
    ok = false;
  }
  std::printf("test_desktop_bootstrap: rc=%d state=%d => %s\n", rc,
              state_dir ? 1 : 0, ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}
