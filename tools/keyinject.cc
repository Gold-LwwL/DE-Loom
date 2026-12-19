// Validation helper: inject one keystroke via XTest (shortcut checks).
//
// Usage: keyinject <keysym>   e.g. keyinject F2, keyinject colon
//
// Symbols that live on the shifted level of a key (colon, underscore, slash,
// ...) are pressed with Shift automatically, so synthetic input matches what
// a real keyboard sends.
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
  KeyCode code = XKeysymToKeycode(display, sym);
  bool need_shift = false;
  if (code != 0) {
    // Verify the unshifted keysym really is `sym`; otherwise look for a
    // keycode whose shifted level matches and press it with Shift held.
    int min_keycode = 0;
    int max_keycode = 0;
    XDisplayKeycodes(display, &min_keycode, &max_keycode);
    int keysyms_per_keycode = 0;
    KeySym* mapping =
        XGetKeyboardMapping(display, static_cast<KeyCode>(min_keycode),
                            max_keycode - min_keycode + 1, &keysyms_per_keycode);
    if (mapping != nullptr) {
      bool direct = false;
      for (int index = 0; index <= max_keycode - min_keycode; ++index) {
        if (mapping[index * keysyms_per_keycode] == sym) {
          direct = true;
          break;
        }
      }
      if (!direct) {
        for (int index = 0; index <= max_keycode - min_keycode; ++index) {
          if (keysyms_per_keycode > 1 &&
              mapping[index * keysyms_per_keycode + 1] == sym) {
            code = static_cast<KeyCode>(min_keycode + index);
            need_shift = true;
            break;
          }
        }
      }
      XFree(mapping);
    }
  }
  if (code == 0) {
    std::fprintf(stderr, "keyinject: unknown keysym %s\n", argv[1]);
    XCloseDisplay(display);
    return 2;
  }
  const KeyCode shift_code = XKeysymToKeycode(display, XK_Shift_L);
  if (need_shift && shift_code != 0) {
    XTestFakeKeyEvent(display, shift_code, True, CurrentTime);
    XFlush(display);
  }
  XTestFakeKeyEvent(display, code, True, CurrentTime);
  XFlush(display);
  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  XTestFakeKeyEvent(display, code, False, CurrentTime);
  if (need_shift && shift_code != 0) {
    XTestFakeKeyEvent(display, shift_code, False, CurrentTime);
  }
  XFlush(display);
  XCloseDisplay(display);
  std::printf("keyinject: sent %s\n", argv[1]);
  return 0;
}
