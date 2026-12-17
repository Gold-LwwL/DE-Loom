// Validation helper: inject one keystroke via XTest (shortcut checks).
//
// Usage: keyinject <keysym>   e.g. keyinject F2
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>

#include <cstdio>
#include <cstring>
#include <thread>
#include <chrono>

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: keyinject <keysym>\n");
    return 2;
  }
  Display* display = XOpenDisplay(nullptr);
  if (display == nullptr) {
    std::fprintf(stderr, "keyinject: cannot open display\n");
    return 2;
  }
  const KeySym sym = XStringToKeysym(argv[1]);
  const KeyCode code = XKeysymToKeycode(display, sym);
  if (code == 0) {
    std::fprintf(stderr, "keyinject: unknown keysym %s\n", argv[1]);
    XCloseDisplay(display);
    return 2;
  }
  XTestFakeKeyEvent(display, code, True, CurrentTime);
  XFlush(display);
  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  XTestFakeKeyEvent(display, code, False, CurrentTime);
  XFlush(display);
  XCloseDisplay(display);
  std::printf("keyinject: sent %s\n", argv[1]);
  return 0;
}
