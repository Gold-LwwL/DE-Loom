// Creates two top-level X11 windows from a single process, for verifying
// window-level multi-instance tracking in the Loom desktop.
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(void) {
  Display* dpy = XOpenDisplay(NULL);
  if (!dpy) { fprintf(stderr, "no display\n"); return 1; }
  Window root = DefaultRootWindow(dpy);
  pid_t pid = getpid();
  Atom pid_atom = XInternAtom(dpy, "_NET_WM_PID", False);

  Window w1 = XCreateSimpleWindow(dpy, root, 10, 10, 200, 150, 0, 0, 0xffffff);
  Window w2 = XCreateSimpleWindow(dpy, root, 30, 30, 200, 150, 0, 0, 0xffff00);
  XStoreName(dpy, w1, "multiwin-1");
  XStoreName(dpy, w2, "multiwin-2");
  XChangeProperty(dpy, w1, pid_atom, XA_CARDINAL, 32, PropModeReplace,
                  (unsigned char*)&pid, 1);
  XChangeProperty(dpy, w2, pid_atom, XA_CARDINAL, 32, PropModeReplace,
                  (unsigned char*)&pid, 1);
  XMapWindow(dpy, w1);
  XMapWindow(dpy, w2);
  XFlush(dpy);
  printf("pid=%d\n", (int)pid);
  fflush(stdout);
  sleep(6);
  return 0;
}
