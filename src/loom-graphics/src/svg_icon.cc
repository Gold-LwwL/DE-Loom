#include "loom/graphics/svg_icon.h"

#include <cairo.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <librsvg/rsvg.h>

#include <cstdio>

namespace loom::graphics {

cairo_surface_t* SvgIcon::render_to_surface(const std::string& svg_data) {
  GError* err = nullptr;
  RsvgHandle* handle =
      rsvg_handle_new_from_data(reinterpret_cast<const guint8*>(svg_data.data()),
                                svg_data.size(), &err);
  if (handle == nullptr) {
    if (err != nullptr) {
      g_error_free(err);
    }
    return nullptr;
  }
  rsvg_handle_set_dpi(handle, 96.0);
  GdkPixbuf* pixbuf = rsvg_handle_get_pixbuf_and_error(handle, &err);
  rsvg_handle_free(handle);
  if (pixbuf == nullptr) {
    if (err != nullptr) {
      g_error_free(err);
    }
    return nullptr;
  }

  const int width = gdk_pixbuf_get_width(pixbuf);
  const int height = gdk_pixbuf_get_height(pixbuf);
  const gboolean has_alpha = gdk_pixbuf_get_has_alpha(pixbuf);
  const guint8* pixels = gdk_pixbuf_get_pixels(pixbuf);
  const int row_stride = gdk_pixbuf_get_rowstride(pixbuf);
  const int channels = gdk_pixbuf_get_n_channels(pixbuf);

  cairo_surface_t* surface = cairo_image_surface_create(
      has_alpha ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24, width, height);
  if (surface == nullptr) {
    g_object_unref(pixbuf);
    return nullptr;
  }

  // Convert GdkPixbuf (non-premultiplied RGB/ARGB) into the cairo image
  // surface format (premultiplied ARGB32 if alpha present).
  unsigned char* dst = cairo_image_surface_get_data(surface);
  const int dst_stride = cairo_image_surface_get_stride(surface);
  const int per_pixel = has_alpha ? 4 : 3;
  for (int y = 0; y < height; ++y) {
    const guint8* src_row = pixels + static_cast<guint32>(y) * row_stride;
    for (int x = 0; x < width; ++x) {
      const guint8* px = src_row + static_cast<guint32>(x) * channels;
      unsigned char* d = dst + static_cast<guint32>(y) * dst_stride +
                         static_cast<guint32>(x) * per_pixel;
      if (has_alpha && channels >= 4) {
        const double a = px[3] / 255.0;
        d[0] = static_cast<unsigned char>(px[2] * a);  // B
        d[1] = static_cast<unsigned char>(px[1] * a);  // G
        d[2] = static_cast<unsigned char>(px[0] * a);  // R
        d[3] = px[3];                                   // A
      } else {
        d[0] = px[2];
        d[1] = px[1];
        d[2] = px[0];
        d[3] = 255;
      }
    }
  }
  cairo_surface_mark_dirty(surface);

  g_object_unref(pixbuf);
  return surface;
}

bool SvgIcon::load(const std::string& svg_id, const std::string& svg_data) {
  for (const auto& entry : cache_) {
    if (entry.id == svg_id && entry.surface != nullptr) {
      return true;
    }
  }
  cairo_surface_t* surface = render_to_surface(svg_data);
  if (surface == nullptr) {
    return false;
  }
  cache_.push_back(Entry{svg_id, surface});
  return true;
}

cairo_surface_t* SvgIcon::get(const std::string& svg_id) const {
  for (const auto& entry : cache_) {
    if (entry.id == svg_id) {
      return entry.surface;
    }
  }
  return nullptr;
}

void SvgIcon::unload(const std::string& svg_id) {
  for (auto& entry : cache_) {
    if (entry.id == svg_id) {
      if (entry.surface != nullptr) {
        cairo_surface_destroy(entry.surface);
        entry.surface = nullptr;
      }
      break;
    }
  }
}

}  // namespace loom::graphics
