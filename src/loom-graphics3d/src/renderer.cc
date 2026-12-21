#include "loom/graphics3d/renderer.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

namespace loom::graphics3d {

namespace {

struct ThemePalette {
  float background[3];
  float grid[3];
  float nodes[3][3];
};

const ThemePalette& theme_palette(int theme) {
  static const ThemePalette kDark = {
      {0.035f, 0.045f, 0.065f},
      {0.20f, 0.30f, 0.42f},
      {{0.20f, 0.62f, 0.95f}, {0.24f, 0.78f, 0.55f}, {0.95f, 0.43f, 0.28f}}};
  static const ThemePalette kNeon = {
      {0.02f, 0.01f, 0.06f},
      {0.35f, 0.15f, 0.55f},
      {{0.10f, 0.95f, 0.95f}, {0.70f, 0.20f, 0.95f}, {1.00f, 0.30f, 0.60f}}};
  static const ThemePalette kPaper = {
      {0.92f, 0.92f, 0.90f},
      {0.55f, 0.58f, 0.62f},
      {{0.20f, 0.42f, 0.75f}, {0.22f, 0.60f, 0.40f}, {0.85f, 0.35f, 0.20f}}};
  if (theme == 1) {
    return kNeon;
  }
  if (theme == 2) {
    return kPaper;
  }
  return kDark;
}

ThemePalette effective_palette(int theme, const float overrides[5][3],
                               const bool active[5]) {
  ThemePalette palette = theme_palette(theme);
  if (active[0]) {
    for (int channel = 0; channel < 3; ++channel) {
      palette.background[channel] = overrides[0][channel];
    }
  }
  if (active[1]) {
    for (int channel = 0; channel < 3; ++channel) {
      palette.grid[channel] = overrides[1][channel];
    }
  }
  for (int node = 0; node < 3; ++node) {
    if (!active[2 + node]) {
      continue;
    }
    for (int channel = 0; channel < 3; ++channel) {
      palette.nodes[node][channel] = overrides[2 + node][channel];
    }
  }
  return palette;
}

void node_color(const ThemePalette& palette, int color, float out[3]) {
  const int index = (color >= 0 && color < 3) ? color : 0;
  out[0] = palette.nodes[index][0];
  out[1] = palette.nodes[index][1];
  out[2] = palette.nodes[index][2];
}

void draw_unit_cube() {
  glBegin(GL_QUADS);
  glNormal3f(1.0f, 0.0f, 0.0f);
  glVertex3f(0.5f, -0.5f, -0.5f);
  glVertex3f(0.5f, 0.5f, -0.5f);
  glVertex3f(0.5f, 0.5f, 0.5f);
  glVertex3f(0.5f, -0.5f, 0.5f);

  glNormal3f(-1.0f, 0.0f, 0.0f);
  glVertex3f(-0.5f, -0.5f, 0.5f);
  glVertex3f(-0.5f, 0.5f, 0.5f);
  glVertex3f(-0.5f, 0.5f, -0.5f);
  glVertex3f(-0.5f, -0.5f, -0.5f);

  glNormal3f(0.0f, 1.0f, 0.0f);
  glVertex3f(-0.5f, 0.5f, -0.5f);
  glVertex3f(-0.5f, 0.5f, 0.5f);
  glVertex3f(0.5f, 0.5f, 0.5f);
  glVertex3f(0.5f, 0.5f, -0.5f);

  glNormal3f(0.0f, -1.0f, 0.0f);
  glVertex3f(-0.5f, -0.5f, 0.5f);
  glVertex3f(-0.5f, -0.5f, -0.5f);
  glVertex3f(0.5f, -0.5f, -0.5f);
  glVertex3f(0.5f, -0.5f, 0.5f);

  glNormal3f(0.0f, 0.0f, 1.0f);
  glVertex3f(-0.5f, -0.5f, 0.5f);
  glVertex3f(0.5f, -0.5f, 0.5f);
  glVertex3f(0.5f, 0.5f, 0.5f);
  glVertex3f(-0.5f, 0.5f, 0.5f);

  glNormal3f(0.0f, 0.0f, -1.0f);
  glVertex3f(0.5f, -0.5f, -0.5f);
  glVertex3f(-0.5f, -0.5f, -0.5f);
  glVertex3f(-0.5f, 0.5f, -0.5f);
  glVertex3f(0.5f, 0.5f, -0.5f);
  glEnd();
}

void draw_cube_wire(float scale_x, float scale_y, float scale_z) {
  const float x = scale_x * 0.55f;
  const float y = scale_y * 0.55f;
  const float z = scale_z * 0.55f;
  glBegin(GL_LINE_LOOP);
  glVertex3f(-x, -y, -z);
  glVertex3f(x, -y, -z);
  glVertex3f(x, y, -z);
  glVertex3f(-x, y, -z);
  glEnd();
  glBegin(GL_LINE_LOOP);
  glVertex3f(-x, -y, z);
  glVertex3f(x, -y, z);
  glVertex3f(x, y, z);
  glVertex3f(-x, y, z);
  glEnd();
  glBegin(GL_LINES);
  glVertex3f(-x, -y, -z);
  glVertex3f(-x, -y, z);
  glVertex3f(x, -y, -z);
  glVertex3f(x, -y, z);
  glVertex3f(x, y, -z);
  glVertex3f(x, y, z);
  glVertex3f(-x, y, -z);
  glVertex3f(-x, y, z);
  glEnd();
}

void multiply_matrices(const float a[16], const float b[16], float out[16]) {
  for (int column = 0; column < 4; ++column) {
    for (int row = 0; row < 4; ++row) {
      float sum = 0.0f;
      for (int k = 0; k < 4; ++k) {
        sum += a[k * 4 + row] * b[column * 4 + k];
      }
      out[column * 4 + row] = sum;
    }
  }
}

}  // namespace

SpatialRenderer::SpatialRenderer() = default;

SpatialRenderer::~SpatialRenderer() { release(); }

x11::DisplayConnection& SpatialRenderer::active_display() {
  return external_display_ != nullptr ? *external_display_ : display_;
}

bool SpatialRenderer::create(int width, int height, const std::string& title) {
  if (initialized_) {
    return true;
  }
  if (display_.display() == nullptr) {
    return false;
  }
  Display* dpy = display_.display();
  XSetWindowAttributes attrs = {};
  attrs.event_mask = ExposureMask;
  Window created =
      XCreateWindow(dpy, DefaultRootWindow(dpy), 0, 0,
                    static_cast<unsigned int>(std::max(1, width)),
                    static_cast<unsigned int>(std::max(1, height)), 0,
                    CopyFromParent, InputOutput, CopyFromParent,
                    CWEventMask, &attrs);
  if (created == None) {
    return false;
  }
  window_ = created;
  owns_window_ = true;
  XStoreName(dpy, window_, title.c_str());
  XMapWindow(dpy, window_);
  XSync(dpy, False);
  if (!context_.init(display_, window_)) {
    return false;
  }
  version_info_ = context_.version_info();
  renderer_info_ = context_.renderer_info();
  initialized_ = true;
  return true;
}

bool SpatialRenderer::create_child(loom::x11::DisplayConnection& display,
                                   Window parent, int width, int height,
                                   const std::string& title) {
  if (initialized_) {
    return true;
  }
  if (display.display() == nullptr || parent == None) {
    return false;
  }
  context_.release();
  if (hud_texture_ != 0) {
    hud_texture_ = 0;
  }

  int attribs[] = {GLX_RGBA,
                         True,
                         GLX_DOUBLEBUFFER,
                         True,
                         GLX_DEPTH_SIZE,
                         16,
                         GLX_RED_SIZE,
                         8,
                         GLX_GREEN_SIZE,
                         8,
                         GLX_BLUE_SIZE,
                         8,
                         None};
  XVisualInfo* visual =
      glXChooseVisual(display.display(), display.screen(), attribs);
  if (visual == nullptr) {
    visual = glXChooseVisual(display.display(), display.screen(), nullptr);
  }
  if (visual == nullptr) {
    return false;
  }

  Colormap colormap =
      XCreateColormap(display.display(), parent, visual->visual, AllocNone);
  XSetWindowAttributes attrs = {};
  attrs.colormap = colormap;
  attrs.border_pixel = 0;
  attrs.event_mask = ExposureMask;
  Window child =
      XCreateWindow(display.display(), parent, 0, 0,
                    static_cast<unsigned int>(std::max(1, width)),
                    static_cast<unsigned int>(std::max(1, height)), 0,
                    visual->depth, InputOutput, visual->visual,
                    CWColormap | CWBorderPixel | CWEventMask, &attrs);
  XFree(visual);
  if (child == None) {
    XFreeColormap(display.display(), colormap);
    return false;
  }
  window_ = child;
  owns_window_ = true;
  external_display_ = &display;
  colormap_ = colormap;
  XInstallColormap(display.display(), colormap_);
  XStoreName(display.display(), window_, title.c_str());
  XMapWindow(display.display(), window_);
  XSync(display.display(), False);
  if (!context_.init(display, window_)) {
    XDestroyWindow(display.display(), window_);
    XFreeColormap(display.display(), colormap);
    colormap_ = None;
    window_ = 0;
    external_display_ = nullptr;
    owns_window_ = false;
    return false;
  }
  version_info_ = context_.version_info();
  renderer_info_ = context_.renderer_info();
  initialized_ = true;
  return true;
}

void SpatialRenderer::setup_gl_context() {}

bool SpatialRenderer::render_frame(Camera& camera, Scene& scene) {
  if (!initialized_ || external_display_ == nullptr) {
    return false;
  }
  if (!context_.make_current()) {
    return false;
  }
  Display* dpy = external_display_->display();
  XWindowAttributes attrs = {};
  if (XGetWindowAttributes(dpy, window_, &attrs) == 0) {
    return false;
  }
  const int width = std::max(1, attrs.width);
  const int height = std::max(1, attrs.height);
  glViewport(0, 0, width, height);

  camera.set_aspect(static_cast<float>(width) / static_cast<float>(height));
  camera.update_view();
  camera.update_projection();
  const std::vector<float>& view = camera.view_buffer();
  const std::vector<float>& projection = camera.projection_buffer();

  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  glMultMatrixf(projection.data());
  glMatrixMode(GL_MODELVIEW);
  glLoadIdentity();
  glMultMatrixf(view.data());

  static const GLfloat ambient[] = {0.28f, 0.31f, 0.36f, 1.0f};
  static const GLfloat diffuse[] = {0.88f, 0.90f, 0.96f, 1.0f};
  static const GLfloat light_position[] = {4.0f, 7.0f, 5.0f, 1.0f};
  glLightfv(GL_LIGHT0, GL_AMBIENT, ambient);
  glLightfv(GL_LIGHT0, GL_DIFFUSE, diffuse);
  glLightfv(GL_LIGHT0, GL_POSITION, light_position);
  glEnable(GL_LIGHT0);
  glEnable(GL_LIGHTING);
  glEnable(GL_COLOR_MATERIAL);
  glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
  glShadeModel(GL_SMOOTH);

  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LEQUAL);
  const ThemePalette clear_palette =
      effective_palette(theme_, color_overrides_, color_override_active_);
  glClearColor(clear_palette.background[0], clear_palette.background[1],
               clear_palette.background[2], 1.0f);
  glClearDepth(1.0);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  if (!decorations_enabled_) {
    // Flat-surface panels (timeline) keep only the clear color; their 2D
    // content is drawn by draw_timeline() below.
  } else {
    draw_floor(scene);
    draw_axes(scene);
    draw_connections(scene);
    draw_nodes(scene);
  }
  draw_hud(width, height);
  draw_border(width, height);
  draw_timeline(width, height);

  return context_.swap_buffers();
}

void SpatialRenderer::set_timeline_surface(const uint8_t* rgba, int width,
                                           int height) {
  if (rgba == nullptr || width <= 0 || height <= 0) {
    return;
  }
  timeline_data_.assign(rgba, rgba + static_cast<std::size_t>(width) * height * 4);
  timeline_width_ = width;
  timeline_height_ = height;
  timeline_dirty_ = true;
}

void SpatialRenderer::set_decorations_enabled(bool enabled) {
  decorations_enabled_ = enabled;
}

void SpatialRenderer::set_hud_texture(const uint8_t* rgba, int width,
                                      int height) {
  if (rgba == nullptr || width <= 0 || height <= 0) {
    return;
  }
  hud_data_.assign(rgba, rgba + static_cast<size_t>(width) * height * 4);
  hud_width_ = width;
  hud_height_ = height;
  hud_target_height_ = std::min(512, std::max(12, height));
  hud_dirty_ = true;
}

void SpatialRenderer::set_theme(int theme) {
  theme_ = (theme >= 0 && theme <= 2) ? theme : 0;
}

void SpatialRenderer::set_color_override(int role, float red, float green,
                                         float blue) {
  if (role < 0 || role >= 5) {
    return;
  }
  color_overrides_[role][0] = std::max(0.0f, std::min(1.0f, red));
  color_overrides_[role][1] = std::max(0.0f, std::min(1.0f, green));
  color_overrides_[role][2] = std::max(0.0f, std::min(1.0f, blue));
  color_override_active_[role] = true;
}

void SpatialRenderer::clear_color_overrides() {
  for (int role = 0; role < 5; ++role) {
    color_override_active_[role] = false;
  }
}

void SpatialRenderer::set_border_enabled(bool enabled) {
  border_enabled_ = enabled;
}

void SpatialRenderer::set_border_rect(int x, int y, int width, int height) {
  border_x_ = x;
  border_y_ = y;
  border_w_ = width;
  border_h_ = height;
}

void SpatialRenderer::set_border_animated(bool enabled) {
  border_animated_ = enabled;
}

// Marching-ants style border: short dashes distributed along the rectangle
// perimeter, scrolling with `border_phase_` and modulated in brightness so
// the active workspace reads as "alive".
void SpatialRenderer::draw_border(int width, int height) {
  if (!border_enabled_) {
    return;
  }
  const int bx = border_x_;
  const int by = border_y_;
  const int bw = border_w_ > 0 ? border_w_ : width;
  const int bh = border_h_ > 0 ? border_h_ : height;
  if (bw <= 8 || bh <= 8) {
    return;
  }
  const float left = static_cast<float>(bx) + 1.5f;
  const float top = static_cast<float>(by) + 1.5f;
  const float right = static_cast<float>(bx + bw) - 1.5f;
  const float bottom = static_cast<float>(by + bh) - 1.5f;
  const float per = 2.0f * ((right - left) + (bottom - top));
  if (per <= 1.0f) {
    return;
  }

  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();
  glOrtho(0.0, static_cast<double>(width), static_cast<double>(height), 0.0,
          -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_LIGHTING);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glLineWidth(2.0f);

  const int dashes = 64;
  const float step = per / static_cast<float>(dashes);
  const float dash_len = step * 0.55f;
  if (border_animated_) {
    border_phase_ = std::fmod(border_phase_ + 1.6f, per);
  }
  const float offset = border_phase_;
  const float w = right - left;
  const float h = bottom - top;
  auto point_at = [&](float s, float& px, float& py) {
    float t = std::fmod(s, per);
    if (t < 0.0f) {
      t += per;
    }
    if (t < w) {
      px = left + t;
      py = top;
      return;
    }
    t -= w;
    if (t < h) {
      px = right;
      py = top + t;
      return;
    }
    t -= h;
    if (t < w) {
      px = right - t;
      py = bottom;
      return;
    }
    t -= w;
    px = left;
    py = bottom - t;
  };

  for (int index = 0; index < dashes; ++index) {
    const float start = static_cast<float>(index) * step + offset;
    float x1 = 0.0f;
    float y1 = 0.0f;
    float x2 = 0.0f;
    float y2 = 0.0f;
    point_at(start, x1, y1);
    point_at(start + dash_len, x2, y2);
    const float glow =
        0.5f + 0.5f * std::sin(static_cast<float>(index) * 0.45f +
                               border_phase_ * 0.08f);
    glColor4f(0.10f + 0.25f * glow, 0.85f, 1.0f, 0.35f + 0.60f * glow);
    glBegin(GL_LINES);
    glVertex2f(x1, y1);
    glVertex2f(x2, y2);
    glEnd();
  }

  glDisable(GL_BLEND);
  glEnable(GL_DEPTH_TEST);
  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
  glPopMatrix();
}

bool SpatialRenderer::upload_timeline_texture() {
  if (!timeline_dirty_ || timeline_data_.empty() ||
      timeline_width_ <= 0 || timeline_height_ <= 0) {
    return timeline_texture_ != 0;
  }
  if (timeline_texture_ == 0) {
    glGenTextures(1, &timeline_texture_);
  }
  glBindTexture(GL_TEXTURE_2D, timeline_texture_);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, timeline_width_, timeline_height_,
               0, GL_RGBA, GL_UNSIGNED_BYTE, timeline_data_.data());
  timeline_dirty_ = false;
  return true;
}

// The desktop renders the whole timeline (divisions, lanes, labels, icons)
// with Cairo into an RGBA image; here it is drawn as a screen-space quad.
void SpatialRenderer::draw_timeline(int width, int height) {
  if (!upload_timeline_texture() || timeline_texture_ == 0 ||
      timeline_width_ <= 0 || timeline_height_ <= 0 || width <= 0 ||
      height <= 0) {
    return;
  }
  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();
  glOrtho(0.0, static_cast<double>(width), static_cast<double>(height), 0.0,
          -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_LIGHTING);
  glEnable(GL_TEXTURE_2D);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glBindTexture(GL_TEXTURE_2D, timeline_texture_);
  glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
  glBegin(GL_QUADS);
  glTexCoord2f(0.0f, 0.0f);
  glVertex2f(0.0f, 0.0f);
  glTexCoord2f(1.0f, 0.0f);
  glVertex2f(static_cast<float>(width), 0.0f);
  glTexCoord2f(1.0f, 1.0f);
  glVertex2f(static_cast<float>(width), static_cast<float>(height));
  glTexCoord2f(0.0f, 1.0f);
  glVertex2f(0.0f, static_cast<float>(height));
  glEnd();
  glDisable(GL_BLEND);
  glDisable(GL_TEXTURE_2D);
  glEnable(GL_DEPTH_TEST);
  glEnable(GL_LIGHTING);
  glMatrixMode(GL_MODELVIEW);
  glPopMatrix();
  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
}

bool SpatialRenderer::upload_hud_texture() {
  if (!hud_dirty_ || hud_data_.empty() || hud_width_ <= 0 ||
      hud_height_ <= 0) {
    return hud_texture_ != 0;
  }
  if (hud_texture_ == 0) {
    glGenTextures(1, &hud_texture_);
  }
  glBindTexture(GL_TEXTURE_2D, hud_texture_);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, hud_width_, hud_height_, 0, GL_RGBA,
               GL_UNSIGNED_BYTE, hud_data_.data());
  hud_dirty_ = false;
  return true;
}

void SpatialRenderer::draw_hud(int width, int height) {
  if (!upload_hud_texture() || hud_texture_ == 0 || hud_width_ <= 0 ||
      hud_height_ <= 0) {
    return;
  }
  const float hud_height =
      std::min(static_cast<float>(height) * 0.95f,
               static_cast<float>(hud_target_height_));
  const float hud_width =
      hud_height * static_cast<float>(hud_width_) /
      static_cast<float>(hud_height_);
  const float x0 = 8.0f;
  const float y0 = std::max(4.0f, (static_cast<float>(height) - hud_height) *
                                     0.08f);

  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();
  glOrtho(0.0, static_cast<double>(width), static_cast<double>(height), 0.0,
          -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_LIGHTING);
  glEnable(GL_TEXTURE_2D);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glBindTexture(GL_TEXTURE_2D, hud_texture_);
  glColor4f(0.94f, 0.96f, 1.0f, 0.96f);
  glBegin(GL_QUADS);
  glTexCoord2f(0.0f, 0.0f);
  glVertex2f(x0, y0);
  glTexCoord2f(1.0f, 0.0f);
  glVertex2f(x0 + hud_width, y0);
  glTexCoord2f(1.0f, 1.0f);
  glVertex2f(x0 + hud_width, y0 + hud_height);
  glTexCoord2f(0.0f, 1.0f);
  glVertex2f(x0, y0 + hud_height);
  glEnd();
  glDisable(GL_BLEND);
  glDisable(GL_TEXTURE_2D);
  glEnable(GL_DEPTH_TEST);
  glEnable(GL_LIGHTING);
  glMatrixMode(GL_MODELVIEW);
  glPopMatrix();
  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
}

void SpatialRenderer::draw_axes(const Scene& scene) {
  (void)scene;
  glDisable(GL_LIGHTING);
  glLineWidth(1.5f);
  glBegin(GL_LINES);
  glColor3f(0.85f, 0.25f, 0.25f);
  glVertex3f(0.0f, 0.0f, 0.0f);
  glVertex3f(1.2f, 0.0f, 0.0f);
  glColor3f(0.25f, 0.85f, 0.35f);
  glVertex3f(0.0f, 0.0f, 0.0f);
  glVertex3f(0.0f, 1.2f, 0.0f);
  glColor3f(0.25f, 0.55f, 0.95f);
  glVertex3f(0.0f, 0.0f, 0.0f);
  glVertex3f(0.0f, 0.0f, 1.2f);
  glEnd();
  glEnable(GL_LIGHTING);
}

void SpatialRenderer::draw_floor(const Scene& scene) {
  double min_x = scene.bounds_min_x();
  double max_x = scene.bounds_max_x();
  double min_z = scene.bounds_min_y();
  double max_z = scene.bounds_max_y();
  if (std::isnan(min_x) || std::isnan(max_x) || min_x <= -1e5 || max_x >= 1e5) {
    min_x = -5.0;
    max_x = 5.0;
  }
  if (std::isnan(min_z) || std::isnan(max_z) || min_z <= -1e5 || max_z >= 1e5) {
    min_z = -3.0;
    max_z = 3.0;
  }
  if (max_x - min_x < 1.0) {
    max_x = min_x + 1.0;
  }
  if (max_z - min_z < 1.0) {
    max_z = min_z + 1.0;
  }

  const auto nice_step = [](double span) {
    const double raw = span / 10.0;
    const double exponent = std::pow(10.0, std::floor(std::log10(raw)));
    const double normalized = raw / exponent;
    double step = 1.0;
    if (normalized >= 5.0) {
      step = 5.0;
    } else if (normalized >= 2.0) {
      step = 2.0;
    }
    return std::max(exponent * step, 0.1);
  };
  const double step_x = nice_step(max_x - min_x);
  const double step_z = nice_step(max_z - min_z);

  glDisable(GL_LIGHTING);
  glLineWidth(1.0f);
  glBegin(GL_LINES);
  const ThemePalette floor_palette =
      effective_palette(theme_, color_overrides_, color_override_active_);
  glColor3f(floor_palette.grid[0], floor_palette.grid[1], floor_palette.grid[2]);
  for (double x = min_x; x <= max_x + 1e-6; x += step_x) {
    glVertex3f(static_cast<float>(x), 0.0f, static_cast<float>(min_z));
    glVertex3f(static_cast<float>(x), 0.0f, static_cast<float>(max_z));
  }
  for (double z = min_z; z <= max_z + 1e-6; z += step_z) {
    glVertex3f(static_cast<float>(min_x), 0.0f, static_cast<float>(z));
    glVertex3f(static_cast<float>(max_x), 0.0f, static_cast<float>(z));
  }
  glEnd();
  glEnable(GL_LIGHTING);
}

void SpatialRenderer::draw_connections(const Scene& scene) {
  glDisable(GL_LIGHTING);
  glColor3f(0.92f, 0.78f, 0.42f);
  glLineWidth(1.4f);
  glBegin(GL_LINES);
  for (const auto& connection : scene.connections()) {
    const ObjectSpec* from = nullptr;
    const ObjectSpec* to = nullptr;
    for (const auto& node : scene.nodes()) {
      if (node.spec.id == connection.from) {
        from = &node.spec;
      }
      if (node.spec.id == connection.to) {
        to = &node.spec;
      }
    }
    if (from == nullptr || to == nullptr) {
      continue;
    }
    glVertex3f(static_cast<float>(from->position[0]),
               static_cast<float>(from->position[1]),
               static_cast<float>(from->position[2]));
    glVertex3f(static_cast<float>(to->position[0]),
               static_cast<float>(to->position[1]),
               static_cast<float>(to->position[2]));
  }
  glEnd();
  glEnable(GL_LIGHTING);
}

void SpatialRenderer::draw_cube(const ObjectSpec& spec) {
  float color[3] = {0.2f, 0.62f, 0.95f};
  const ThemePalette palette =
      effective_palette(theme_, color_overrides_, color_override_active_);
  node_color(palette, spec.color, color);
  glColor3f(color[0], color[1], color[2]);
  glPushMatrix();
  glTranslatef(static_cast<float>(spec.position[0]),
               static_cast<float>(spec.position[1]),
               static_cast<float>(spec.position[2]));
  glRotatef(static_cast<float>(spec.rotation[1] * 180.0 / M_PI), 0.0f, 1.0f,
            0.0f);
  glRotatef(static_cast<float>(spec.rotation[0] * 180.0 / M_PI), 1.0f, 0.0f,
            0.0f);
  glRotatef(static_cast<float>(spec.rotation[2] * 180.0 / M_PI), 0.0f, 0.0f,
            1.0f);
  const float scale_x = static_cast<float>(std::max(0.02, spec.scale[0]));
  const float scale_y = static_cast<float>(std::max(0.02, spec.scale[1]));
  const float scale_z = static_cast<float>(std::max(0.02, spec.scale[2]));
  glScalef(scale_x, scale_y, scale_z);
  draw_unit_cube();
  if (spec.selected) {
    glDisable(GL_LIGHTING);
    glColor3f(1.0f, 0.72f, 0.24f);
    glLineWidth(1.5f);
    draw_cube_wire(1.0f, 1.0f, 1.0f);
    glEnable(GL_LIGHTING);
  }
  glPopMatrix();
}

void SpatialRenderer::draw_nodes(const Scene& scene) {
  for (const auto& node : scene.nodes()) {
    if (node.spec.visible) {
      draw_cube(node.spec);
    }
  }
}

bool SpatialRenderer::pick_node(float ndc_x, float ndc_y) {
  if (!initialized_ || external_display_ == nullptr) {
    return false;
  }
  if (!context_.make_current()) {
    return false;
  }
  Camera probe = camera_;
  probe.update_view();
  probe.update_projection();
  float clip_matrix[16] = {0};
  multiply_matrices(probe.projection_buffer().data(),
                    probe.view_buffer().data(), clip_matrix);

  double best = 1e30;
  std::string best_id;
  for (const auto& node : scene_.nodes()) {
    const float x = static_cast<float>(node.spec.position[0]);
    const float y = static_cast<float>(node.spec.position[1]);
    const float z = static_cast<float>(node.spec.position[2]);
    const float cx = clip_matrix[0] * x + clip_matrix[4] * y +
                     clip_matrix[8] * z + clip_matrix[12];
    const float cy = clip_matrix[1] * x + clip_matrix[5] * y +
                     clip_matrix[9] * z + clip_matrix[13];
    const float cw = clip_matrix[3] * x + clip_matrix[7] * y +
                     clip_matrix[11] * z + clip_matrix[15];
    if (cw == 0.0f) {
      continue;
    }
    const double dx = cx / cw - ndc_x;
    const double dy = cy / cw - ndc_y;
    const double distance = dx * dx + dy * dy;
    if (distance < best) {
      best = distance;
      best_id = node.spec.id;
    }
  }
  if (!best_id.empty()) {
    scene_.select_node_by_id(best_id, true);
    return true;
  }
  return false;
}

bool SpatialRenderer::pick_node_in(const Camera& camera, const Scene& scene,
                                   float ndc_x, float ndc_y,
                                   std::string& picked_id,
                                   const std::vector<std::string>& skip_ids,
                                   double max_distance) {
  picked_id.clear();
  Camera probe = camera;
  probe.update_view();
  probe.update_projection();
  float clip_matrix[16] = {0};
  multiply_matrices(probe.projection_buffer().data(),
                    probe.view_buffer().data(), clip_matrix);

  double best = 1e30;
  for (const auto& node : scene.nodes()) {
    if (std::find(skip_ids.begin(), skip_ids.end(), node.spec.id) !=
        skip_ids.end()) {
      continue;
    }
    const float x = static_cast<float>(node.spec.position[0]);
    const float y = static_cast<float>(node.spec.position[1]);
    const float z = static_cast<float>(node.spec.position[2]);
    const float cx = clip_matrix[0] * x + clip_matrix[4] * y +
                     clip_matrix[8] * z + clip_matrix[12];
    const float cy = clip_matrix[1] * x + clip_matrix[5] * y +
                     clip_matrix[9] * z + clip_matrix[13];
    const float cw = clip_matrix[3] * x + clip_matrix[7] * y +
                     clip_matrix[11] * z + clip_matrix[15];
    if (cw == 0.0f) {
      continue;
    }
    const double dx = cx / cw - ndc_x;
    const double dy = cy / cw - ndc_y;
    const double distance = dx * dx + dy * dy;
    if (distance < best && distance <= max_distance) {
      best = distance;
      picked_id = node.spec.id;
    }
  }
  return !picked_id.empty();
}

void SpatialRenderer::resize(int width, int height) {
  if (!initialized_) {
    return;
  }
  context_.resize(width, height);
}

void SpatialRenderer::release() {
  if (hud_texture_ != 0 && context_.initialized()) {
    if (context_.make_current()) {
      glDeleteTextures(1, &hud_texture_);
    }
    hud_texture_ = 0;
  }
  hud_dirty_ = false;
  if (context_.initialized()) {
    context_.release();
  }
  if (owns_window_ && window_ != 0 && external_display_ != nullptr) {
    XDestroyWindow(external_display_->display(), window_);
  } else if (owns_window_ && window_ != 0 && display_.display() != nullptr) {
    XDestroyWindow(display_.display(), window_);
  }
  if (colormap_ != None && external_display_ != nullptr) {
    XFreeColormap(external_display_->display(), colormap_);
    colormap_ = None;
  }
  window_ = 0;
  owns_window_ = false;
  external_display_ = nullptr;
  initialized_ = false;
}

}  // namespace loom::graphics3d
