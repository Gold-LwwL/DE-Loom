// Unit tests for the P1 desktop foundation: embedding policy (only own
// launched processes are torn down), config loader, and desktop layout
// container creation (integration test when a DISPLAY is available).

#include "loom/desktop/config.h"
#include "loom/desktop/desktop.h"
#include "loom/desktop/embedding_policy.h"

#include <X11/Xlib.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <sys/wait.h>

namespace {

int test_embedding_policy() {
  loom::desktop::EmbeddingPolicy policy;

  // A real child process registered as owned by Loom.
  pid_t owned = fork();
  if (owned == 0) {
    sleep(30);
    _exit(0);
  }
  policy.register_started("test-owned", owned);

  // An unrelated child that Loom did NOT launch (not registered).
  pid_t unrelated = fork();
  if (unrelated == 0) {
    sleep(30);
    _exit(0);
  }

  int cleaned = policy.cleanup_own();

  // Owned child must be terminated (cleanup_own reaps it).
  const bool owned_gone = ::kill(owned, 0) != 0;  // ESRCH
  // Unrelated child must still be alive.
  const bool unrelated_alive = ::kill(unrelated, 0) == 0;

  bool ok = cleaned >= 1 && owned_gone && unrelated_alive;
  std::printf(
      "test_embedding_policy: cleaned=%d owned(pid=%d)=%s unrelated(pid=%d)=%s\n",
      cleaned, owned, owned_gone ? "terminated" : "STILL-ALIVE",
      unrelated, unrelated_alive ? "alive" : "KILLED");

  // Test cleanup for the unrelated process.
  ::kill(unrelated, SIGTERM);
  waitpid(unrelated, nullptr, 0);

  std::printf("test_embedding_policy: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_config_loader() {
  loom::desktop::DesktopConfig config;
  const std::string env_display = "envloom";
  {
    setenv("LOOM_DISPLAY", env_display.c_str(), 1);
    setenv("LOOM_LOG_LEVEL", "warn", 1);
    loom::desktop::ConfigLoader loader("");
    if (!loader.load()) {
      std::printf("test_config_loader: load failed\n");
      return 1;
    }
    config = loader.config();
  }
  bool ok = config.display_name == env_display && config.log_level == "warn";
  std::printf("test_config_loader: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_desktop_layout(Display* dpy) {
  const int w = 800, h = 600;
  loom::desktop::DesktopConfig config;
  config.display_name = "loom-test";
  config.log_dir = "~/.loom-test";
  loom::desktop::LoomDesktop desktop(config);
  desktop.create_layout();

  bool ok = true;
  for (int i = 0; i < 5; ++i) {
    if (desktop.container(i).window == None) {
      std::printf("test_desktop_layout: missing container %s\n",
                  desktop.container(i).name.c_str());
      ok = false;
    }
  }
  std::printf("test_desktop_layout: main title=%s, containers=%zu: %s\n",
              desktop.title().c_str(), 5, ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

}  // namespace

int main() {
  int rc = 0;
  rc |= test_embedding_policy();
  rc |= test_config_loader();

  const char* display = std::getenv("DISPLAY");
  if (display == nullptr || display[0] == '\0') {
    std::printf("test_desktop_layout: SKIP (no DISPLAY)\n");
  } else {
    // Display* cannot be constructed here; LoomDesktop connects to DISPLAY
    // internally. Use the entry guard: if no X connection, skip integration.
    Display* dpy = XOpenDisplay(display);
    if (dpy == nullptr) {
      std::printf("test_desktop_layout: SKIP (no X on %s)\n", display);
    } else {
      rc |= test_desktop_layout(dpy);
    }
    XCloseDisplay(dpy);
  }
  return rc;
}
