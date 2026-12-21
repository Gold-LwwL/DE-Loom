#include "loom/graphics/layout.h"

#include <fstream>
#include <utility>

namespace loom::graphics {

LayoutEngine LayoutEngine::default_profile() {
  LayoutEngine engine;
  engine.regions_ = {
      {"top", RegionSide::Top, default_size("top"), 12},
      {"left", RegionSide::Left, default_size("left"), 64},
      {"center", RegionSide::Center, default_size("center"), 0},
      {"right", RegionSide::Right, default_size("right"), 120},
      {"bottom", RegionSide::Bottom, default_size("bottom"), 120},
  };
  return engine;
}

int LayoutEngine::default_size(const std::string& name) {
  if (name == "top") return 30;
  if (name == "left") return 160;
  if (name == "center") return 0;
  if (name == "right") return 280;
  if (name == "bottom") return 200;
  return 0;
}

LayoutEngine::LayoutEngine() = default;

void LayoutEngine::resize(int width, int height) {
  width_ = width;
  height_ = height;
  recompute();
}

void LayoutEngine::recompute() {
  rects_.clear();

  // Collapsed/hidden regions take no space; the remaining area reallocates.
  auto effective = [](const RegionSpec& r) {
    return (r.visible && !r.collapsed) ? r.size : 0;
  };

  int top_h = 0, bottom_h = 0, left_w = 0, right_w = 0;
  for (const auto& r : regions_) {
    switch (r.side) {
      case RegionSide::Top: top_h = effective(r); break;
      case RegionSide::Bottom: bottom_h = effective(r); break;
      case RegionSide::Left: left_w = effective(r); break;
      case RegionSide::Right: right_w = effective(r); break;
      case RegionSide::Center: break;
    }
  }

  // Clamp edge sizes to the available space so geometry stays inside the main
  // window across resolutions (P0-B requirement 7). Left/right are clamped
  // sequentially so their combined width never exceeds the window width;
  // top/bottom likewise for the height.
  auto clamp_edge = [](int value, int available) {
    if (value < 0) return 0;
    if (available < 0) return 0;
    return value < available ? value : available;
  };
  left_w = clamp_edge(left_w, width_ - right_w);
  right_w = clamp_edge(right_w, width_ - left_w);
  bottom_h = clamp_edge(bottom_h, height_ - top_h);
  top_h = clamp_edge(top_h, height_ - bottom_h);

  const int mid_y = top_h;
  const int mid_h = height_ - top_h - bottom_h;
  const int mid_x = left_w;
  const int mid_w = width_ - left_w - right_w;

  for (const auto& r : regions_) {
    RegionRect rect;
    rect.name = r.name;
    rect.visible = r.visible;
    rect.collapsed = r.collapsed;
    const bool take_space = r.visible && !r.collapsed;
    switch (r.side) {
      case RegionSide::Top:
        rect.x = 0;
        rect.y = 0;
        rect.w = take_space ? width_ : 0;
        rect.h = take_space ? top_h : 0;
        break;
      case RegionSide::Bottom:
        rect.x = 0;
        rect.y = height_ - (take_space ? bottom_h : 0);
        rect.w = take_space ? width_ : 0;
        rect.h = take_space ? bottom_h : 0;
        break;
      case RegionSide::Left:
        rect.x = 0;
        rect.y = mid_y;
        rect.w = take_space ? left_w : 0;
        rect.h = take_space ? mid_h : 0;
        break;
      case RegionSide::Right:
        rect.x = width_ - (take_space ? right_w : 0);
        rect.y = mid_y;
        rect.w = take_space ? right_w : 0;
        rect.h = take_space ? mid_h : 0;
        break;
      case RegionSide::Center:
        rect.x = mid_x;
        rect.y = mid_y;
        rect.w = take_space ? mid_w : 0;
        rect.h = take_space ? mid_h : 0;
        break;
    }
    rects_.push_back(std::move(rect));
  }
}

bool LayoutEngine::adjust_region(const std::string& name, int size) {
  bool found = false;
  for (auto& region : regions_) {
    if (region.name == name) {
      // Clamp to the configured minimum thickness so regions never shrink
      // below their minimum (P0-B, min-size limits).
      region.size = size < region.min_size ? region.min_size : (size < 0 ? 0 : size);
      found = true;
      break;
    }
  }
  if (!found) {
    return false;
  }
  recompute();
  return true;
}

bool LayoutEngine::collapse_region(const std::string& name) {
  bool found = false;
  for (auto& region : regions_) {
    if (region.name == name) {
      region.visible = false;
      region.collapsed = true;
      found = true;
      break;
    }
  }
  if (!found) {
    return false;
  }
  recompute();
  return true;
}

bool LayoutEngine::restore_region(const std::string& name) {
  bool found = false;
  for (auto& region : regions_) {
    if (region.name == name) {
      region.visible = true;
      region.collapsed = false;
      found = true;
      break;
    }
  }
  if (!found) {
    return false;
  }
  recompute();
  return true;
}

const RegionRect* LayoutEngine::find(const std::string& name) const {
  for (const auto& r : rects_) {
    if (r.name == name) {
      return &r;
    }
  }
  return nullptr;
}

bool LayoutEngine::save_profile(const std::string& path) const {
  std::ofstream out(path);
  if (!out.is_open()) {
    return false;
  }
  for (const auto& region : regions_) {
    if (region.visible) {
      out << region.name << "=" << region.size << "\n";
    } else {
      out << region.name << "=off\n";
    }
  }
  out.flush();
  return out.good();
}

bool LayoutEngine::load_profile(const std::string& path) {
  std::ifstream in(path);
  if (!in.is_open()) {
    return false;
  }
  std::vector<RegionSpec> regions = regions_;
  std::string line;
  while (std::getline(in, line)) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
      continue;
    }
    const std::string name = line.substr(0, eq);
    const std::string value = line.substr(eq + 1);
    for (auto& region : regions) {
      if (region.name == name) {
        if (value == "off") {
          region.visible = false;
          region.collapsed = true;
        } else {
          region.size = std::stoi(value);
          region.visible = true;
          region.collapsed = false;
        }
        break;
      }
    }
  }
  regions_ = std::move(regions);
  recompute();
  return true;
}

}  // namespace loom::graphics
