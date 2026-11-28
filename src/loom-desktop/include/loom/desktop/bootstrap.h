#pragma once

#include "loom/desktop/config.h"
#include "loom/desktop/desktop.h"

#include "loom/platform/event_store.h"
#include "loom/platform/question_store.h"

namespace loom::desktop {

// Session bootstrap (docs/13 platform layer): DISPLAY detection -> logging ->
// config -> SQLite stores -> minimal font check -> Loom desktop (main window
// + layout + embedded xterm) -> pump loop -> safe teardown.
//
// The bootstrap only initializes and runs the desktop; it never executes shell
// commands (docs/03/14 boundary).
class SessionBootstrap {
 public:
  // Runs the full bootstrap session. Returns process exit code:
  // 0 = clean exit (desktop closed), 1 = desktop closed by event,
  // 2 = environment/setup error.
  // close_after_ms: 0 = run until the desktop closes itself; > 0 = validate
  // runs close after the deadline through the same close path.
  static int run(const DesktopConfig& config, int close_after_ms = 0);
};

}  // namespace loom::desktop
