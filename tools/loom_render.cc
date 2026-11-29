// P2 render test: runs the desktop layout, paints frames via the Cairo/Pango
// renderer, and captures each region window to PPM files for reproducible
// render test records.
//
// Usage:
//   loom-render [--seconds-ms N] [--out DIR]
//
// Writes:
//   <out>/<region>.ppm (one PPM per layout region)
//   <out>/frame-stats.txt (render statistics)

#include "loom/desktop/config.h"
#include "loom/desktop/desktop.h"
#include "loom/x11/display.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

namespace {

struct Options {
  int seconds_ms = 2000;
  std::string out_dir = "/tmp/loom-render";
};

Options parse_options(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto next = [&]() -> const char* {
      return (i + 1 < argc) ? argv[++i] : nullptr;
    };
    if (arg == "--seconds-ms") {
      options.seconds_ms = std::atoi(next());
    } else if (arg == "--out") {
      options.out_dir = next();
    }
  }
  return options;
}

// Writes an XImage as a binary PPM (P6). TrueColor 24/32bpp ZPixmap.
bool write_ppm(const std::string& path, XImage* image) {
  const int width = image->width;
  const int height = image->height;
  const int bits_per_pixel = image->bits_per_pixel;
  const int bytes_per_pixel = bits_per_pixel / 8;
  if (width <= 0 || height <= 0 || bytes_per_pixel < 3) {
    return false;
  }

  // Per-pixel byte offset of each channel.
  int off_r = 0, off_g = 1, off_b = 2;
  if (bytes_per_pixel == 4) {
    // 32bpp: channel order is B,G,R,X on little-endian TrueColor.
    off_r = 2;
    off_g = 1;
    off_b = 0;
  }
  const unsigned char* data =
      reinterpret_cast<const unsigned char*>(image->data);

  FILE* f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) {
    return false;
  }
  std::fprintf(f, "%P6\n%d %d\n255\n", width, height);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const unsigned char* px =
          data + static_cast<size_t>(y) * image->bytes_per_line +
          static_cast<size_t>(x) * bytes_per_pixel;
      std::fputc(px[off_r], f);
      std::fputc(px[off_g], f);
      std::fputc(px[off_b], f);
    }
  }
  std::fclose(f);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  const Options options = parse_options(argc, argv);
  if (::access(options.out_dir.c_str(), F_OK) != 0) {
    ::mkdir(options.out_dir.c_str(), 0755);
  }

  loom::desktop::DesktopConfig config;
  config.display_name = "loom-render";
  config.log_dir = options.out_dir;

  loom::desktop::LoomDesktop desktop(config);
  desktop.create_layout();
  desktop.init_graphics();
  desktop.embed_xterm();

  // Pump the desktop event loop until the deadline; the idle path paints one
  // render frame per cycle, so frames are painted before capture.
  desktop.pump_until_close(options.seconds_ms);

  Display* dpy = desktop.display_conn()->display();
  for (int i = 0; i < 5; ++i) {
    const auto& container = desktop.container(i);
    if (container.window == 0) {
      continue;
    }
    XWindowAttributes attrs;
    if (XGetWindowAttributes(dpy, container.window, &attrs) == 0) {
      continue;
    }
    XImage* image = XGetImage(dpy, container.window, 0, 0,
                              static_cast<unsigned int>(attrs.width),
                              static_cast<unsigned int>(attrs.height),
                              AllPlanes, ZPixmap);
    if (image == nullptr) {
      std::fprintf(stderr, "loom-render: XGetImage failed for %s\n",
                    container.name.c_str());
      continue;
    }
    const std::string path = options.out_dir + "/" + container.name + ".ppm";
    if (write_ppm(path, image)) {
      std::printf("captured %s (%dx%d)\n", path.c_str(), attrs.width,
                  attrs.height);
    }
    XDestroyImage(image);
  }

  const std::string stats_path = options.out_dir + "/frame-stats.txt";
  FILE* stats_file = std::fopen(stats_path.c_str(), "w");
  if (stats_file != nullptr) {
    std::fprintf(stats_file, "%s\n", desktop.frame_stats_summary().c_str());
    std::fclose(stats_file);
    std::printf("frame stats: %s\n", stats_path.c_str());
  }

  desktop.embedding_policy().cleanup_own();
  return 0;
}