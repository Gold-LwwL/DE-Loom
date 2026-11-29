#include "loom/graphics/renderer.h"

#include <cairo-xlib.h>
#include <pango/pangocairo.h>

#include <glib-object.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace loom::graphics {

namespace {

constexpr const char* kDefaultSvg =
    "<svg xmlns='http://www.w3.org/2000/svg' width='64' height='64'>"
    "<rect x='8' y='8' width='48' height='48' rx='8' fill='#4a90d9'/>"
    "<circle cx='32' cy='32' r='10' fill='#ffffff'/></svg>";

}  // namespace

Renderer::~Renderer() {
  for (auto& surface : surfaces_) {
    if (surface != nullptr) {
      cairo_surface_destroy(surface);
    }
  }
  if (font_ != nullptr) {
    pango_font_description_free(font_);
  }
}

bool Renderer::setup_font() {
  font_ = pango_font_description_new();
  if (font_ == nullptr) {
    return false;
  }
  pango_font_description_set_family(font_, "Noto Sans CJK SC");
  pango_font_description_set_size(font_, 12 * PANGO_SCALE);
  return true;
}

bool Renderer::init(loom::x11::DisplayConnection& display, LayoutEngine* layout,
                    FrameStats* stats, std::vector<RegionWindow> regions) {
  display_ = &display;
  layout_ = layout;
  stats_ = stats;
  regions_ = std::move(regions);
  surfaces_.assign(regions_.size(), nullptr);
  surface_w_.assign(regions_.size(), 0);
  surface_h_.assign(regions_.size(), 0);

  if (!setup_font()) {
    return false;
  }
  icons_.load("loom-mark", kDefaultSvg);
  return true;
}

bool Renderer::ensure_surface(int index, Window window) {
  XWindowAttributes attrs;
  if (XGetWindowAttributes(display_->display(), window, &attrs) == 0) {
    return false;
  }
  if (surfaces_[index] != nullptr &&
      surface_w_[index] == attrs.width && surface_h_[index] == attrs.height) {
    return true;
  }
  cairo_surface_t* surface =
      cairo_xlib_surface_create(display_->display(), window,
                                DefaultVisual(display_->display(),
                                              display_->screen()),
                                attrs.width, attrs.height);
  if (surface == nullptr) {
    return false;
  }
  if (surfaces_[index] != nullptr) {
    cairo_surface_destroy(surfaces_[index]);
  }
  surfaces_[index] = surface;
  surface_w_[index] = attrs.width;
  surface_h_[index] = attrs.height;
  return true;
}

void Renderer::draw_region(int index, const RegionRect& rect) {
  if (!rect.visible || rect.collapsed) {
    return;
  }
  if (!ensure_surface(index, regions_[index].window)) {
    return;
  }
  cairo_surface_t* surface = surfaces_[index];
  cairo_t* cr = cairo_create(surface);

  cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
  cairo_set_source_rgb(cr, 0.08f, 0.09f, 0.11f);
  cairo_paint(cr);

  // Border (local coordinates of the region window).
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
  cairo_set_source_rgba(cr, 0.35f, 0.35f, 0.35f, 0.8f);
  cairo_set_line_width(cr, 1.0);
  cairo_rectangle(cr, 0.5, 0.5, rect.w - 1.0, rect.h - 1.0);
  cairo_stroke(cr);

  // Unicode region title.
  std::string label;
  const std::string& region_name = regions_[index].name;
  if (region_name == "top") {
    label = "顶部";
  } else if (region_name == "left" || region_name == "navigation") {
    label = "导航";
  } else if (region_name == "center" || region_name == "central") {
    label = "应用工作区";
  } else if (region_name == "right" || region_name == "context") {
    label = "上下文";
  } else if (region_name == "bottom" || region_name == "timeline") {
    label = "时间轴";
  } else {
    label = region_name;
  }

  PangoLayout* text = pango_cairo_create_layout(cr);
  pango_layout_set_font_description(text, font_);
  pango_layout_set_text(text, label.c_str(), -1);
  int text_w = 0, text_h = 0;
  pango_layout_get_pixel_size(text, &text_w, &text_h);
  cairo_set_source_rgb(cr, 0.90f, 0.90f, 0.90f);
  cairo_move_to(cr, (rect.w - text_w) / 2.0, (rect.h - text_h) / 2.0);
  pango_cairo_show_layout(cr, text);
  g_object_unref(text);

  // Central host region draws the loaded SVG icon.
  if (regions_[index].name == "center") {
    cairo_surface_t* icon = icons_.get("loom-mark");
    if (icon != nullptr) {
      cairo_set_source_surface(cr, icon, 8, 8);
      cairo_paint(cr);
    }
  }
  cairo_destroy(cr);
}

int64_t Renderer::render_frame() {
  if (layout_ == nullptr || stats_ == nullptr) {
    return 0;
  }
  const auto begin = std::chrono::steady_clock::now();

  for (int i = 0; i < regions_.size(); ++i) {
    draw_region(i, layout_->rects()[i]);
  }

  const auto end = std::chrono::steady_clock::now();
  const int64_t duration_us =
      std::chrono::duration_cast<std::chrono::microseconds>(end - begin).count();
  if (stats_ != nullptr) {
    stats_->record_frame(duration_us);
  }
  return duration_us;
}

}  // namespace loom::graphics
