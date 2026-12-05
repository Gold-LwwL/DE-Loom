#include "loom/graphics3d/gl_context.h"

#include <X11/Xlib.h>

#include <cstring>
#include <stdexcept>

namespace loom::graphics3d {

namespace {

// GLX extension attribute constants (protocol values). The classic GLX 1.1
// API used here does not carry attributes; these remain for future
// capability/extension queries when available.
constexpr int GLX_FLOAT_COLOR_DEPTH_ARB = 0x812B;
constexpr int GLX_DOUBLE_BITS_ARB = 0x812D;
constexpr int GLX_DEPTH_COMPONENT32_ARB = 0x812C;
constexpr int GLX_DEPTH_BUFFER = 0x080003;  // GLX_DEPTH_BUFFER (glx.h)
constexpr int GLX_OPENGL_PROFILE_ARB = 0x0203;

// GLX extension event IDs (protocol values) for VSync capability detection.
constexpr int GLX_EVENT_GLXSYNC = 0x9137;
constexpr int GLX_EVENT_GLX_SYNCS_CAPABILITY = 0x9135;

bool query_glx_event(loom::x11::DisplayConnection& display, int event, int& out) {
  int errorb = 0;
  int eventb = 0;
  if (!glXQueryExtension(display.display(), &errorb, &eventb)) {
    return false;
  }
  if (eventb != event) {
    return false;
  }
  out = event;
  return true;
}

}  // namespace

GLContext::~GLContext() { release(); }

bool GLContext::init(loom::x11::DisplayConnection& display, Window window) {
  if (initialized_ || display.display() == nullptr || window == 0) {
    last_init_error_ = "GLX context init rejected (display unavailable or window missing)";
    return false;
  }
  display_ = &display;
  if (!glx_bind(display, window)) {
    return false;
  }
  initialized_ = true;
  return true;
}

bool GLContext::glx_bind(loom::x11::DisplayConnection& display, Window window) {
  Display* dpy = display.display();
  if (dpy == nullptr) {
    last_init_error_ = "GLX display unavailable";
    return false;
  }
  if (!setup_context(display, window)) {
    last_init_error_ = "GLX context creation failed";
    return false;
  }
  int fb_elements = 0;
  GLXFBConfig* fbs = glXGetFBConfigs(dpy, display.screen(), &fb_elements);
  if (fbs == nullptr || fb_elements <= 0 || fbs[0] == nullptr) {
    last_init_error_ = "GLX FB config unavailable";
    return false;
  }
  GLXDrawable drawable = glXCreateWindow(dpy, fbs[0], window, nullptr);
  if (drawable == 0) {
    last_init_error_ = "GLX window creation failed";
    return false;
  }
  if (!glXMakeCurrent(dpy, drawable, glx_context_)) {
    last_init_error_ = "GLX MakeCurrent failed";
    return false;
  }
  setup_sync_capabilities();
  return true;
}

bool GLContext::resize(int width, int height) {
  (void)width;
  (void)height;
  if (!initialized_ || display_ == nullptr) {
    last_init_error_ = "GLX resize rejected (context not initialized)";
    return false;
  }
  Display* dpy = display_->display();
  if (glx_context_ != nullptr) {
    glXDestroyContext(dpy, glx_context_);
    glx_context_ = nullptr;
    context_ = nullptr;
  }
  initialized_ = false;
  if (!glx_bind(*display_, window_)) {
    return false;
  }
  setup_sync_capabilities();
  depth_buffer_supported();
  double_buffer_supported();
  version_info();
  renderer_info_ = version_info();
  return initialized_;
}

bool GLContext::setup_context(loom::x11::DisplayConnection& display, Window window) {
  (void)window;
  Display* dpy = display.display();
  if (dpy == nullptr) {
    return false;
  }
  XVisualInfo* visual = glXChooseVisual(dpy, display.screen(), nullptr);
  if (visual == nullptr) {
    return false;
  }
  GLXContext context = glXCreateContext(dpy, visual, nullptr, true);
  if (context == nullptr) {
    return false;
  }
  glx_context_ = context;
  context_ = context;
  return true;
}

bool GLContext::setup_sync_capabilities() {
  Display* dpy = display_->display();
  bool glx_sync = false;
  bool syncs_capability = false;
  int glx_sync_value = 0;
  int syncs_capability_value = 0;
  if (query_glx_event(*display_, GLX_EVENT_GLXSYNC, glx_sync_value) &&
      glx_sync_value != 0) {
    glx_sync = true;
  }
  if (query_glx_event(*display_,
                      GLX_EVENT_GLX_SYNCS_CAPABILITY,
                      syncs_capability_value) && syncs_capability_value != 0) {
    syncs_capability = true;
  }
  vsync_supported_ = glx_sync && syncs_capability;
  return true;
}

bool GLContext::depth_buffer_supported() {
  Display* dpy = display_->display();
  int value = 0;
  const bool ok = glXQueryContext(dpy, glx_context_, GLX_DEPTH_BUFFER, &value);
  if (ok) {
    depth_buffer_supported_ = value == GLX_DEPTH_BUFFER;
  }
  return depth_buffer_supported_;
}

bool GLContext::double_buffer_supported() {
  Display* dpy = display_->display();
  int value = 0;
  const bool ok = glXQueryContext(dpy, glx_context_, GLX_DOUBLEBUFFER, &value);
  if (ok) {
    double_buffer_supported_ = value == GLX_DOUBLEBUFFER;
  }
  return double_buffer_supported_;
}

std::string GLContext::version_info() const {
  if (!initialized_) {
    return "GL context not initialized";
  }
  const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
  const char* vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
  const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
  return std::string("GL_VERSION=") + std::string(version) +
         " GL_VENDOR=" + std::string(vendor) +
         " GL_RENDERER=" + std::string(renderer);
}

std::string GLContext::renderer_info() const { return version_info_; }

void GLContext::release_current() {
  Display* dpy = display_->display();
  if (glx_context_ != nullptr) {
    glXDestroyContext(dpy, glx_context_);
    glx_context_ = nullptr;
    context_ = nullptr;
  }
  initialized_ = false;
}

void GLContext::release() {
  if (initialized_) {
    release_current();
  }
}

}  // namespace loom::graphics3d
