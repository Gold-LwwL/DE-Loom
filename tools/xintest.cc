// P0.6 validation: input method integration on an embedded xterm.
//
// Steps:
//   1. create host container, launch xterm (inherits XMODIFIERS=@im=fcitx)
//   2. discover xterm by _NET_WM_PID and reparent into the host
//   3. set input focus to the embedded xterm and verify XGetInputFocus
//   4. inject Ctrl+Space via XTest, type "nihao" via XTest
//   5. verify a candidate window (new override-redirect window) appears
//
// Usage: xintest
// Exit: 0 = candidate window observed, 1 = failure, 2 = environment error.

#include "loom/x11/display.h"
#include "loom/x11/window.h"
#include "loom/x11/embedding.h"

#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <chrono>
#include <vector>

#include <stdlib.h>  // execlp
#include <unistd.h>  // fork, _exit

namespace {

struct Options {
  int host_width = 800;
  int host_height = 600;
};

Options parse_options(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto next = [&]() -> const char* {
      return (i + 1 < argc) ? argv[++i] : nullptr;
    };
    if (arg == "--host-width") options.host_width = std::atoi(next());
    else if (arg == "--host-height") options.host_height = std::atoi(next());
  }
  return options;
}

bool find_override_windows(Display* dpy, Window root, std::vector<Window>& out) {
  Window rr, pr;
  Window* children = nullptr;
  unsigned int n = 0;
  if (XQueryTree(dpy, root, &rr, &pr, &children, &n) == 0) {
    return false;
  }
  out.clear();
  for (unsigned int i = 0; children && i < n; ++i) {
    XWindowAttributes attrs;
    if (XGetWindowAttributes(dpy, children[i], &attrs) == 0) {
      continue;
    }
    if (attrs.override_redirect) {
      out.push_back(children[i]);
    }
  }
  if (children) {
    XFree(children);
  }
  return true;
}

void fake_key(Display* dpy, KeySym sym, bool press) {
  const KeyCode keycode = XKeysymToKeycode(dpy, sym);
  if (keycode != 0) {
    XTestFakeKeyEvent(dpy, keycode, press ? True : False, CurrentTime);
    XFlush(dpy);
  }
}

void fake_type_ascii(Display* dpy, const std::string& text) {
  for (char c : text) {
    if (c == ' ') {
      fake_key(dpy, XK_space, true);
      fake_key(dpy, XK_space, false);
    } else if (c >= 'a' && c <= 'z') {
      // lowercase letters have keysym value == ASCII value
      fake_key(dpy, static_cast<KeySym>(c), true);
      fake_key(dpy, static_cast<KeySym>(c), false);
    } else if (c >= '0' && c <= '9') {
      fake_key(dpy, static_cast<KeySym>(c), true);
      fake_key(dpy, static_cast<KeySym>(c), false);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
  }
}

int run(int argc, char** argv) {
  const Options options = parse_options(argc, argv);

  // Fcitx5 candidate-window validation needs an input method configured for
  // the launched xterm. Skip cleanly when the session has none (same policy
  // as other X11 tests skipping without DISPLAY).
  const char* xmodifiers = std::getenv("XMODIFIERS");
  if (xmodifiers == nullptr || xmodifiers[0] == '\0') {
    std::printf(
        "SKIP: XMODIFIERS unset; no input method configured for candidate "
        "window test\n");
    return 0;
  }

  try {
    loom::x11::DisplayConnection display;
    Display* dpy = display.display();

    loom::x11::BasicWindow host(display, options.host_width, options.host_height,
                                "loom-p0-6-input");
    std::printf("host created: id=0x%lx\n",
                static_cast<unsigned long>(host.window_id()));

    pid_t app_pid = fork();
    if (app_pid == 0) {
      execlp("xterm", "xterm", nullptr);
      _exit(127);
    }
    std::printf("launched xterm (pid=%d), XMODIFIERS=%s\n", app_pid,
                std::getenv("XMODIFIERS") ? std::getenv("XMODIFIERS") : "(unset)");

    std::this_thread::sleep_for(std::chrono::seconds(3));

    // Discover xterm by PID and reparent it into the host.
    loom::x11::WindowDiscoverer discoverer(display);
    Window target = None;
    for (const auto& info : discoverer.discover()) {
      if (info.pid != 0 && static_cast<pid_t>(info.pid) == app_pid &&
          info.is_viewable) {
        target = info.window;
        break;
      }
    }
    if (target == None) {
      std::fprintf(stderr, "loom-x11: xterm window not found\n");
      return 2;
    }
    std::printf("xterm window: 0x%lx\n", static_cast<unsigned long>(target));

    loom::x11::ReparentEngine reparent(display);
    if (!reparent.attach(host.window_id(), target)) {
      std::fprintf(stderr, "loom-x11: reparent failed\n");
      return 2;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    std::printf("reparented xterm into host\n");

    // Focus test: input focus must be settable to the embedded client.
    XSetInputFocus(dpy, target, RevertToParent, CurrentTime);
    XSync(dpy, False);
    Window focus = None;
    int revert = 0;
    XGetInputFocus(dpy, &focus, &revert);
    std::printf("input focus after XSetInputFocus: 0x%lx (expected 0x%lx) %s\n",
                static_cast<unsigned long>(focus),
                static_cast<unsigned long>(target),
                focus == target ? "FOCUS-PASS" : "FOCUS-FAIL");

    std::vector<Window> before;
    if (!find_override_windows(dpy, DefaultRootWindow(dpy), before)) {
      std::fprintf(stderr, "loom-x11: window enumeration failed\n");
      return 2;
    }
    std::printf("override-redirect windows before input: %zu\n", before.size());

    // Activate fcitx5 with Ctrl+Space, then type pinyin.
    fake_key(dpy, XK_Control_L, true);
    fake_key(dpy, XK_space, true);
    fake_key(dpy, XK_space, false);
    fake_key(dpy, XK_Control_L, false);
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    fake_type_ascii(dpy, "nihao");

    // Candidate windows may be transient; poll for up to 5s.
    std::vector<Window> candidates;
    const auto begin_poll = std::chrono::steady_clock::now();
    while (std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - begin_poll) <
           std::chrono::milliseconds(5000)) {
      std::vector<Window> current;
      if (!find_override_windows(dpy, DefaultRootWindow(dpy), current)) {
        break;
      }
      for (Window w : current) {
        bool was_there = false;
        for (Window b : before) {
          if (b == w) {
            was_there = true;
            break;
          }
        }
        if (!was_there) {
          XWindowAttributes attrs;
          if (XGetWindowAttributes(dpy, w, &attrs) != 0) {
            std::printf("new override window: id=0x%lx %dx%d+%d+%d viewable=%d\n",
                        static_cast<unsigned long>(w), attrs.width, attrs.height,
                        attrs.x, attrs.y, attrs.map_state == IsViewable);
            candidates.push_back(w);
          }
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    std::printf("override-redirect windows after input (candidates): %zu\n",
                candidates.size());

    // Close the candidate window.
    fake_key(dpy, XK_Escape, true);
    fake_key(dpy, XK_Escape, false);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));

    if (candidates.empty()) {
      std::printf("FAIL: no fcitx5 candidate window appeared\n");
      return 1;
    }

    std::printf(
        "PASS: fcitx5 candidate window appeared under embedded xterm\n");
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "loom-x11: %s\n", error.what());
    return 2;
  }
}

}  // namespace

int main(int argc, char** argv) { return run(argc, argv); }