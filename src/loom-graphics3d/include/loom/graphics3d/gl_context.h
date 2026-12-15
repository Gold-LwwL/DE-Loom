#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "loom/x11/display.h"

#include <GL/gl.h>
#include <GL/glx.h>

namespace loom::graphics3d {

// RAII ownership of an X11 display + a GLX OpenGL context. Provides
// OpenGL version detection, depth-buffer/double-buffer/VSync capability
// detection, window resize (context re-creation) and resource release.
//
// Uses the classic GLX 1.1 context API (glXCreateContext / glXMakeCurrent /
// glXQueryContext) which the environment's GLX headers provide; GLX extension
// attribute constants are defined locally with their protocol values.
class GLContext {
 public:
  GLContext() = default;
  ~GLContext();
  GLContext(const GLContext&) = delete;
  GLContext& operator=(const GLContext&) = delete;

  // Binds the GLX context to an X11 window (the spatial view window).
  // Returns false on context creation / GLX setup failure.
  bool init(loom::x11::DisplayConnection& display, Window window);

  GLXContext glx_context() { return glx_context_; }

  // Diagnostics: last GLX init/resize failure reason (never silently ignored).
  std::string last_init_error() const { return last_init_error_; }

  bool initialized() const { return initialized_; }

  // OpenGL version strings gathered from the context after MakeCurrent.
  std::string version_info() const;
  std::string renderer_info() const;

  bool depth_buffer_supported();
  bool double_buffer_supported();
  bool vsync_supported() const { return vsync_supported_; }

  // Resizes the active GLX context to match new window geometry (recreates
  // the context when the size changes).
  bool resize(int width, int height);

  // Releases GLX/GL resources (context and current drawable).
  void release();

  // Binds the stored drawable to this context. Must be called before any GL
  // command that targets this context (multiple panels share one X connection).
  bool make_current();

  // Swaps when the selected visual is double buffered; otherwise flushes.
  bool swap_buffers();

  Window window() const { return window_; }

 private:
  bool setup_context(loom::x11::DisplayConnection& display);
  bool setup_sync_capabilities();
  std::string query_version_info() const;
  bool glx_bind(loom::x11::DisplayConnection& display, Window window);
  void release_current();

  std::string last_init_error_ = "";

  loom::x11::DisplayConnection* display_ = nullptr;
  Window window_ = 0;
  bool initialized_ = false;
  bool depth_buffer_supported_ = false;
  bool double_buffer_supported_ = false;
  bool vsync_supported_ = false;
  std::string version_info_;
  std::string renderer_info_;
  void* context_ = nullptr;
  GLXContext glx_context_ = nullptr;
  GLXDrawable drawable_ = 0;
  int width_ = 0;
  int height_ = 0;
};

}  // namespace loom::graphics3d
