#pragma once

#include <cairo.h>
#include <pango/pango.h>

#include "loom/graphics/frame_stats.h"
#include "loom/graphics/layout.h"
#include "loom/graphics/svg_icon.h"

#include "loom/x11/display.h"

#include <string>
#include <vector>

namespace loom::graphics {

// A region window that the renderer draws into (one per layout container).
struct RegionWindow {
  std::string name;
  Window window = 0;
};

// Cairo/X11 2D renderer: draws each layout region into its own container
// window (background, border, Unicode region title, SVG icon for the central
// host). Rendering is driven by the desktop event loop, so background tasks
// (monitor scans) never block UI painting.
class Renderer {
 public:
  Renderer() = default;
  ~Renderer();

  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  // Binds the renderer to the desktop display, layout and region windows,
  // loads fonts and the default SVG icon. Returns false on setup failure.
  bool init(loom::x11::DisplayConnection& display, LayoutEngine* layout,
            FrameStats* stats, std::vector<RegionWindow> regions);

  // Draws one frame into all visible region windows. Returns frame duration
  // in microseconds and records it in FrameStats.
  int64_t render_frame();

 private:
  bool setup_font();
  bool ensure_surface(int index, Window window);
  void draw_region(int index, const RegionRect& rect);

  loom::x11::DisplayConnection* display_ = nullptr;
  LayoutEngine* layout_ = nullptr;
  FrameStats* stats_ = nullptr;
  SvgIcon icons_;
  std::vector<RegionWindow> regions_;
  std::vector<cairo_surface_t*> surfaces_;
  std::vector<int> surface_w_;
  std::vector<int> surface_h_;
  PangoFontDescription* font_ = nullptr;
};

}  // namespace loom::graphics