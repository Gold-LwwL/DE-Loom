#pragma once

#include <cairo.h>
#include <string>
#include <vector>

namespace loom::graphics {

// SVG icon rendering (docs/04: icons prefer SVG; unicode symbols as
// characters, not icon font). Renders SVG bytes into a Cairo image surface.
class SvgIcon {
 public:
  // Loads the SVG bytes into the raster cache (one pixmap per svg id).
  // Returns false if rendering fails.
  bool load(const std::string& svg_id, const std::string& svg_data);

  // Returns the cached Cairo image surface for the icon, or nullptr.
  cairo_surface_t* get(const std::string& svg_id) const;

  // Removes an icon from the cache.
  void unload(const std::string& svg_id);

 private:
  // Renders SVG bytes to a new Cairo image surface (caller owns it).
  // Returns nullptr on failure.
  static cairo_surface_t* render_to_surface(const std::string& svg_data);

  struct Entry {
    std::string id;
    cairo_surface_t* surface = nullptr;
  };
  std::vector<Entry> cache_;
};

}  // namespace loom::graphics
