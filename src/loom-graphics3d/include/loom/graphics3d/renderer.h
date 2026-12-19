#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "loom/graphics3d/camera.h"
#include "loom/graphics3d/gl_context.h"
#include "loom/graphics3d/scene.h"

#include "loom/x11/display.h"

#include <X11/Xlib.h>

namespace loom::graphics3d {

// Spatial renderer: owns the spatial view X11 window and a GLX context, and
// renders the 3D scene (axes, ground grid, nodes, connections, selection
// highlight) with a perspective camera (orbit/pan/zoom, mouse node selection).
// The scene data comes from the shared Scene model (P1.5 unified views).
class SpatialRenderer {
 public:
  SpatialRenderer();
  ~SpatialRenderer();

  SpatialRenderer(const SpatialRenderer&) = delete;
  SpatialRenderer& operator=(const SpatialRenderer&) = delete;

  // Creates the spatial view X11 window and the GLX context.
  bool create(int width, int height, const std::string& title);

  // Creates a spatial view as a child of an existing window while reusing the
  // caller's X connection. Used by the desktop region layout so no second X
  // client connection is opened.
  bool create_child(loom::x11::DisplayConnection& display, Window parent,
                    int width, int height, const std::string& title);

  bool is_initialized() const { return initialized_; }

  // Renders one frame using the supplied camera and scene. Uses the GLX
  // context's current drawable.
  bool render_frame(Camera& camera, Scene& scene);

  // Installs an RGBA texture drawn as a screen-space HUD (region label).
  // The bytes are copied and uploaded lazily on the next render frame.
  void set_hud_texture(const uint8_t* rgba, int width, int height);

  // Visual style preset: 0=dark, 1=neon, 2=paper. Applies to every panel
  // owned by this renderer (background, grid and node palette).
  void set_theme(int theme);
  int theme() const { return theme_; }

  // Optional per-role color overrides on top of the theme palette.
  // role: 0=background, 1=grid, 2..4=node colors (info/warn/alert).
  void set_color_override(int role, float red, float green, float blue);
  void clear_color_overrides();

  // Animated "marching ants" border around a rectangle (screen space). Used
  // by the central region so the active workspace is visible even when an
  // embedded application covers most of the viewport.
  void set_border_enabled(bool enabled);
  void set_border_rect(int x, int y, int width, int height);
  // The marching-ants phase only advances while the region has focus.
  void set_border_animated(bool enabled);

  // Timeline surface: an RGBA image (top-down rows) drawn full-screen over
  // the timeline panel. The desktop renders divisions, lanes, labels and
  // markers with Cairo/Pango so text and icons stay readable.
  void set_timeline_surface(const uint8_t* rgba, int width, int height);

  // 3D decorations (floor, axes, connections, nodes) can be disabled for
  // panels that only show a flat surface (the timeline region).
  void set_decorations_enabled(bool enabled);

  void resize(int width, int height);

  // Picks the node nearest to the projected screen point (NDC) and selects
  // it; returns true on a valid pick.
  bool pick_node(float ndc_x, float ndc_y);

  // Same projection test against an externally owned camera/scene pair (used
  // by embedded desktop panels whose scene is not the renderer-owned one).
  // Pure math: no GL state is changed; returns the picked node id.
  bool pick_node_in(const Camera& camera, const Scene& scene, float ndc_x,
                    float ndc_y, std::string& picked_id,
                    const std::vector<std::string>& skip_ids = {},
                    double max_distance = 0.02);

  // Capability / diagnostics.
  GLContext& context() { return context_; }
  Window window() const { return window_; }
  Scene& scene() { return scene_; }
  Camera& camera() { return camera_; }
  const std::string& version_info() const { return version_info_; }
  const std::string& renderer_info() const { return renderer_info_; }
  bool depth_buffer_supported() { return context_.depth_buffer_supported(); }
  bool double_buffer_supported() { return context_.double_buffer_supported(); }
  bool vsync_supported() const { return context_.vsync_supported(); }

  void release();

 private:
  void setup_gl_context();
  void draw_frame(const Camera& camera, const Scene& scene);
  void draw_axes(const Scene& scene);
  void draw_grid(const Scene& scene);
  void draw_nodes(const Scene& scene);
  void draw_connections(const Scene& scene);
  void draw_cube(const ObjectSpec& spec);
  void draw_floor(const Scene& scene);
  void draw_hud(int width, int height);
  void draw_border(int width, int height);
  void draw_timeline(int width, int height);
  bool upload_timeline_texture();
  bool upload_hud_texture();

  loom::x11::DisplayConnection& active_display();

  loom::x11::DisplayConnection* external_display_ = nullptr;
  Colormap colormap_ = None;
  GLuint hud_texture_ = 0;
  std::vector<uint8_t> hud_data_;
  int hud_width_ = 0;
  int hud_height_ = 0;
  int hud_target_height_ = 20;
  bool hud_dirty_ = false;
  int theme_ = 0;
  float color_overrides_[5][3] = {};
  bool color_override_active_[5] = {};
  bool border_enabled_ = false;
  bool border_animated_ = false;
  int border_x_ = 0;
  int border_y_ = 0;
  int border_w_ = 0;
  int border_h_ = 0;
  float border_phase_ = 0.0f;
  GLuint timeline_texture_ = 0;
  std::vector<uint8_t> timeline_data_;
  int timeline_width_ = 0;
  int timeline_height_ = 0;
  bool timeline_dirty_ = false;
  bool decorations_enabled_ = true;

  loom::x11::DisplayConnection display_;
  Window window_ = 0;
  bool initialized_ = false;
  bool owns_window_ = false;
  Scene scene_;
  Camera camera_;
  GLContext context_;
  std::string version_info_;
  std::string renderer_info_;
};

}  // namespace loom::graphics3d
