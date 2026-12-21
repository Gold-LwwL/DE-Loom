#pragma once

#include <string>
#include <vector>

namespace loom::graphics {

// Layout regions of the unified desktop main window (docs/04 central layout).
enum class RegionSide { Top, Left, Center, Right, Bottom };

// One placeholder widget/region in the layout.
struct RegionSpec {
  std::string name;
  RegionSide side = RegionSide::Center;
  // Preferred thickness for edge regions (width for left/right, height for
  // top/bottom). Central region takes the remaining space.
  int size = 0;
  // Minimum thickness after adjustment (P0-B: region size limits). Zero =
  // no minimum. Hidden/collapsed regions always take no space.
  int min_size = 0;
  bool visible = true;
  bool collapsed = false;
};

// Computed geometry of one region inside the main window.
struct RegionRect {
  std::string name;
  int x = 0, y = 0, w = 0, h = 0;
  bool visible = true;
  bool collapsed = false;
};

// Layout engine: computes region rectangles for a given window size, supports
// region adjust (size), collapse and restore, and profile save/load.
//
// Single-threaded by design (P0-D: only the desktop main/UI thread touches
// the layout model); the monitor scan thread only detects display changes and
// signals the UI loop to reconcile the layout. This keeps the render and
// sync paths free of shared-mutable-state races.
class LayoutEngine {
 public:
  LayoutEngine();

  // Default P2 profile: header/top, left nav, central host, right context,
  // bottom timeline.
  static LayoutEngine default_profile();

  // Default preferred thickness for a structural region name (top/left/
  // center/right/bottom). Center is 0 because it takes the remaining space.
  static int default_size(const std::string& name);

  // Resizes the available area and recomputes rectangles.
  void resize(int width, int height);
  int width() const { return width_; }
  int height() const { return height_; }

  // Adjusts a region's preferred thickness; returns false if unknown.
  bool adjust_region(const std::string& name, int size);

  // Collapse / restore a region; returns false if unknown.
  bool collapse_region(const std::string& name);
  bool restore_region(const std::string& name);

  const RegionRect* find(const std::string& name) const;
  const std::vector<RegionRect>& rects() const { return rects_; }

  // Saves the current profile (region sizes/visibility) as key=value text;
  // loads one back. Returns false on I/O failure.
  bool save_profile(const std::string& path) const;
  bool load_profile(const std::string& path);

 private:
  void recompute();

  int width_ = 0;
  int height_ = 0;
  std::vector<RegionSpec> regions_;
  std::vector<RegionRect> rects_;
};

}  // namespace loom::graphics
