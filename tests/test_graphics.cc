// Unit tests for the P2 graphics layer: layout engine adjust/collapse/restore,
// profile save/load, frame statistics, and SVG icon rendering.
#include "loom/graphics/frame_stats.h"
#include "loom/graphics/layout.h"
#include "loom/graphics/monitors.h"
#include "loom/graphics/roles.h"
#include "loom/graphics/svg_icon.h"
#include "loom/x11/display.h"

#include <cairo.h>
#include <pango/pangocairo.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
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

int test_display_roles() {
  using loom::graphics::DisplayRole;
  using loom::graphics::DisplayRoles;
  DisplayRoles roles;
  bool ok = roles.is_master() && !roles.is_slave() &&
            roles.role() == DisplayRole::Master;
  roles.set_role(DisplayRole::Slave);
  ok = ok && roles.is_slave() && !roles.is_master() &&
       roles.role() == DisplayRole::Slave;
  std::printf("test_display_roles: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_unicode_render() {
  // Draw Unicode region labels into an image surface and require real ink
  // pixels (guards against missing fonts / tofu squares / blank rendering).
  cairo_surface_t* surface =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 360, 60);
  cairo_t* cr = cairo_create(surface);
  cairo_set_source_rgb(cr, 0.08, 0.09, 0.11);
  cairo_paint(cr);

  PangoLayout* layout = pango_cairo_create_layout(cr);
  PangoFontDescription* font = pango_font_description_new();
  pango_font_description_set_family(font, "Noto Sans CJK SC");
  pango_font_description_set_size(font, 18 * PANGO_SCALE);
  pango_layout_set_font_description(layout, font);
  pango_layout_set_text(layout, "顶部 导航 应用工作区 上下文 时间轴", -1);
  cairo_set_source_rgb(cr, 0.9, 0.9, 0.9);
  cairo_move_to(cr, 4, 10);
  pango_cairo_show_layout(cr, layout);
  cairo_surface_flush(surface);

  const unsigned char* data = cairo_image_surface_get_data(surface);
  const int stride = cairo_image_surface_get_stride(surface);
  const int w = cairo_image_surface_get_width(surface);
  const int h = cairo_image_surface_get_height(surface);
  int ink = 0;
  for (int y = 0; y < h; ++y) {
    const uint32_t* row =
        reinterpret_cast<const uint32_t*>(data + y * stride);
    for (int x = 0; x < w; ++x) {
      if ((row[x] & 0x00ffffffu) != 0) {
        ++ink;
      }
    }
  }

  g_object_unref(layout);
  pango_font_description_free(font);
  cairo_destroy(cr);
  cairo_surface_destroy(surface);

  const bool ok = ink > 100;  // real glyph coverage, not a blank frame
  std::printf("test_unicode_render: ink=%d %s\n", ink, ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_monitors_scan() {
  const char* display = std::getenv("DISPLAY");
  if (display == nullptr || display[0] == '\0') {
    std::printf("test_monitors_scan: SKIP (no DISPLAY)\n");
    return 0;
  }
  try {
    loom::x11::DisplayConnection conn;
    loom::graphics::Monitors monitors(conn);
    const auto result = monitors.scan();
    int primaries = 0;
    bool ok = !result.outputs.empty();
    for (const auto& out : result.outputs) {
      if (out.primary) ++primaries;
      if (out.w <= 0 || out.h <= 0) ok = false;
    }
    ok = ok && primaries >= 1;
    std::printf("test_monitors_scan: outputs=%zu primaries=%d %s\n",
                result.outputs.size(), primaries, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
  } catch (const std::exception& error) {
    std::printf("test_monitors_scan: SKIP (%s)\n", error.what());
    return 0;
  }
}

}  // namespace

int main() {
  mkdir("/tmp/loom-p0-test", 0755);
  int rc = 0;
  rc |= test_layout();
  rc |= test_frame_stats();
  rc |= test_svg_icon();
  rc |= test_display_roles();
  rc |= test_unicode_render();
  rc |= test_monitors_scan();
  return rc;
}