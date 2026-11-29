// Unit tests for the P2 graphics layer: layout engine adjust/collapse/restore,
// profile save/load, frame statistics, and SVG icon rendering.
#include "loom/graphics/frame_stats.h"
#include "loom/graphics/layout.h"
#include "loom/graphics/svg_icon.h"

#include <cairo.h>

#include <cstdio>
#include <string>

#include <sys/stat.h>

namespace {

int test_layout() {
  using loom::graphics::LayoutEngine;
  LayoutEngine engine = LayoutEngine::default_profile();
  engine.resize(800, 600);

  const auto* top = engine.find("top");
  const auto* left = engine.find("left");
  const auto* center = engine.find("center");
  const auto* right = engine.find("right");
  const auto* bottom = engine.find("bottom");
  bool ok = top != nullptr && left != nullptr && center != nullptr &&
            right != nullptr && bottom != nullptr;
  ok = ok && top->h == 30 && left->w == 160 && right->w == 280 &&
       bottom->h == 200;
  ok = ok && center->w == 800 - 160 - 280 && center->h == 600 - 30 - 200;

  // Adjust a region.
  ok = ok && engine.adjust_region("left", 100);
  const auto* left2 = engine.find("left");
  ok = ok && left2->w == 100;

  // Collapse / restore.
  ok = ok && engine.collapse_region("bottom");
  const auto* bottom2 = engine.find("bottom");
  ok = ok && bottom2->collapsed && !bottom2->visible && bottom2->h == 0;
  ok = ok && engine.restore_region("bottom");
  const auto* bottom3 = engine.find("bottom");
  ok = ok && bottom3->visible && !bottom3->collapsed && bottom3->h == 200;

  // Profile round-trip.
  const std::string path = "/tmp/loom-p0-test/layout-profile.txt";
  ok = ok && engine.save_profile(path);
  LayoutEngine loaded = LayoutEngine::default_profile();
  loaded.resize(800, 600);
  ok = ok && loaded.load_profile(path);
  const auto* loaded_left = loaded.find("left");
  ok = ok && loaded_left->w == 100;

  std::printf("test_layout: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_frame_stats() {
  using loom::graphics::FrameStats;
  FrameStats stats;
  stats.record_frame(1000);
  stats.record_frame(2000);
  stats.record_frame(40000);  // long frame => dropped estimate
  bool ok = stats.frames() == 3 && stats.avg_frame_time_us() > 0 &&
            stats.dropped_frames() > 0;
  std::printf("test_frame_stats: %s (%s)\n", ok ? "PASS" : "FAIL",
              stats.summary().c_str());
  return ok ? 0 : 1;
}

int test_svg_icon() {
  using loom::graphics::SvgIcon;
  SvgIcon icons;
  const std::string svg =
      "<svg xmlns='http://www.w3.org/2000/svg' width='32' height='32'>"
      "<rect width='32' height='32' fill='#4a90d9'/></svg>";
  bool ok = icons.load("mark", svg);
  cairo_surface_t* surface = icons.get("mark");
  ok = ok && surface != nullptr;
  if (surface != nullptr) {
    ok = ok && cairo_image_surface_get_width(surface) == 32 &&
         cairo_image_surface_get_height(surface) == 32;
  }
  std::printf("test_svg_icon: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

}  // namespace

int main() {
  mkdir("/tmp/loom-p0-test", 0755);
  int rc = 0;
  rc |= test_layout();
  rc |= test_frame_stats();
  rc |= test_svg_icon();
  return rc;
}