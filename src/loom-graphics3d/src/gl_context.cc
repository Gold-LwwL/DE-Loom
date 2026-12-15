#include "loom/graphics3d/gl_context.h"

#include <X11/Xlib.h>

namespace loom::graphics3d {

GLContext::~GLContext() { release(); }

bool GLContext::init(loom::x11::DisplayConnection& display, Window window) {
  if (initialized_ || display.display() == nullptr || window == 0) {
    last_init_error_ =
        "GLX context init rejected (display unavailable or window missing)";
    return false;
  }
  display_ = &display;
  window_ = window;
  width_ = 0;
  height_ = 0;
  if (!setup_context(display)) {
    return false;
  }
  if (!glx_bind(display, window)) {
    return false;
  }
  initialized_ = true;
  return true;
}

bool GLContext::setup_context(loom::x11::DisplayConnection& display) {
  Display* dpy = display.display();
  if (dpy == nullptr) {
    last_init_error_ = "GLX display unavailable";
    return false;
  }

  int attribs[] = {GLX_RGBA,
                         True,
                         GLX_DOUBLEBUFFER,
                         True,
                         GLX_DEPTH_SIZE,
                         24,
                         GLX_RED_SIZE,
                         8,
                         GLX_GREEN_SIZE,
                         8,
                         GLX_BLUE_SIZE,
                         8,
                         GLX_ALPHA_SIZE,
                         8,
                         None};
  XVisualInfo* visual = glXChooseVisual(dpy, display.screen(), attribs);
  if (visual == nullptr) {
    visual = glXChooseVisual(dpy, display.screen(), nullptr);
  }
  if (visual == nullptr) {
    last_init_error_ = "no GLX visual available";
    return false;
  }

  GLXContext context = glXCreateContext(dpy, visual, nullptr, True);
  XFree(visual);
  if (context == nullptr) {
    last_init_error_ = "GLX context creation failed";
    return false;
  }
  glx_context_ = context;
  context_ = context;
  return true;
}

bool GLContext::glx_bind(loom::x11::DisplayConnection& display, Window window) {
  Display* dpy = display.display();
  if (dpy == nullptr || glx_context_ == nullptr) {
    last_init_error_ = "GLX bind rejected (display or context missing)";
    return false;
  }
  drawable_ = window;
  if (!glXMakeCurrent(dpy, drawable_, glx_context_)) {
    last_init_error_ = "GLX MakeCurrent failed";
    drawable_ = 0;
    return false;
  }
  depth_buffer_supported();
  double_buffer_supported();
  setup_sync_capabilities();
  version_info_ = query_version_info();
  renderer_info_ = version_info_;
  return true;
}

bool GLContext::make_current() {
  if (display_ == nullptr || glx_context_ == nullptr) {
    last_init_error_ = "GLX MakeCurrent rejected (context not initialized)";
    return false;
  }
  if (display_ == nullptr || drawable_ == 0 || glx_context_ == nullptr) {
    last_init_error_ = "GLX MakeCurrent rejected (drawable missing)";
    return false;
  }
  if (!glXMakeCurrent(display_->display(), drawable_, glx_context_)) {
    last_init_error_ = "GLX MakeCurrent failed";
    return false;
  }
  return true;
}

bool GLContext::swap_buffers() {
  if (!make_current()) {
    return false;
  }
  if (double_buffer_supported_) {
    glXSwapBuffers(display_->display(), drawable_);
  } else {
    glFlush();
  }
  return true;
}

bool GLContext::resize(int width, int height) {
  width_ = width > 0 ? width : 0;
  height_ = height > 0 ? height : 0;
  if (!make_current()) {
    return false;
  }
  // The drawable is the same X window; the renderer updates its viewport from
  // the actual window geometry each frame. No context recreation is needed.
  return true;
}

bool GLContext::setup_sync_capabilities() {
  Display* dpy = display_ != nullptr ? display_->display() : nullptr;
  vsync_supported_ = false;
  if (dpy == nullptr) {
    return false;
  }
  int event_base = 0;
  int error_base = 0;
  if (!glXQueryExtension(dpy, &error_base, &event_base)) {
    return false;
  }
  // VSync is optional for the spatial panels; never let capability detection
  // prevent rendering.
  return true;
}

bool GLContext::depth_buffer_supported() {
  depth_buffer_supported_ = false;
  if (display_ == nullptr || glx_context_ == nullptr ||
      drawable_ == 0) {
    return false;
  }
  int value = 0;
  glGetIntegerv(GL_DEPTH_BITS, &value);
  if (value > 0) {
    depth_buffer_supported_ = true;
  }
  return depth_buffer_supported_;
}

bool GLContext::double_buffer_supported() {
  double_buffer_supported_ = false;
  if (display_ == nullptr || glx_context_ == nullptr ||
      drawable_ == 0) {
    return false;
  }
  int value = 0;
  glGetIntegerv(GL_DOUBLEBUFFER, &value);
  if (value != 0) {
    double_buffer_supported_ = true;
  }
  return double_buffer_supported_;
}

std::string GLContext::query_version_info() const {
  const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
  const char* vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
  const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
  return std::string("GL_VERSION=") + std::string(version != nullptr ? version : "") +
         " GL_VENDOR=" + std::string(vendor != nullptr ? vendor : "") +
         " GL_RENDERER=" + std::string(renderer != nullptr ? renderer : "");
}

std::string GLContext::version_info() const {
  if (!initialized_) {
    return "GL context not initialized";
  }
  return version_info_;
}

std::string GLContext::renderer_info() const { return renderer_info_; }

void GLContext::release_current() {
  if (display_ == nullptr) {
    return;
  }
  Display* dpy = display_->display();
  if (dpy == nullptr) {
    return;
  }
  if (glx_context_ != nullptr) {
    glXMakeCurrent(dpy, None, nullptr);
    glXDestroyContext(dpy, glx_context_);
    glx_context_ = nullptr;
    context_ = nullptr;
  }
  drawable_ = 0;
  initialized_ = false;
}

void GLContext::release() {
  if (initialized_ || glx_context_ != nullptr) {
    release_current();
  }
}

}  // namespace loom::graphics3d
