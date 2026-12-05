#include "loom/graphics3d/renderer.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cmath>
#include <cstring>
#include <string>
#include <utility>

namespace loom::graphics3d {

namespace {

// Ground plane helpers (grid geometry uses z=0 plane).
float origin_z0(double z) { (void)z; return 0.0f; }
float origin_y0(double y) { (void)y; return 0.0f; }
float origin_x0(double x) { (void)x; return 0.0f; }

float transform_point(float m[16], float x, float y, float z, float out[3]) {
  float w = 0.0f;
  // Matrix4 is column-major (m[col*4 + row]); matrices are fed to GL as
  // column-major (glMultMatrixf), so the projection and view transforms above
  // must be interpreted with the same layout.
  out[0] = m[0] * x + m[4] * y + m[8] * z + m[12] * w;
  out[1] = m[1] * x + m[5] * y + m[9] * z + m[13] * w;
  out[2] = m[2] * x + m[6] * y + m[10] * z + m[14] * w;
  w = m[3] * x + m[7] * y + m[11] * z + m[15] * w;
  return w;
}

}  // namespace

SpatialRenderer::SpatialRenderer() = default;
SpatialRenderer::~SpatialRenderer() { release(); }

bool SpatialRenderer::create(int width, int height, const std::string& title) {
  if (!initialized_) {
    if (!display_.display()) {
      return false;
    }
    Display* dpy = display_.display();
    XSetWindowAttributes attrs = {0};
    Window created = XCreateWindow(dpy, DefaultRootWindow(dpy), 0, 0, width, height, 0,
                                  CopyFromParent, InputOutput, CopyFromParent,
                                  CWEventMask | CWBackingStore, &attrs);
    if (created == None) {
      return false;
    }
    window_ = created;
    XStoreName(dpy, window_, title.c_str());
    XMapWindow(dpy, window_);
    XSync(dpy, False);
  }
  if (!context_.init(display_, window_)) {
    return false;
  }
  // Capture version/renderer info into the shared renderer diagnostics.
  version_info_ = context_.version_info();
  renderer_info_ = context_.renderer_info();
  initialized_ = true;
  return true;
}

void SpatialRenderer::setup_gl_context() {
  (void)0;
}

bool SpatialRenderer::render_frame(Camera& camera, Scene& scene) {
  if (!initialized_) {
    return false;
  }
  Display* dpy = display_.display();
  glXMakeCurrent(dpy, glXGetCurrentDrawable(), context_.glx_context());

  // Camera projection + view (computed and stored on update).
  float view[16] = {0};
  float proj[16] = {0};
  camera.update_view();
  camera.update_projection();
  for (int i = 0; i < 16; ++i) view[i] = camera.view_buffer()[i];
  for (int i = 0; i < 16; ++i) proj[i] = camera.projection_buffer()[i];

  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  glMultMatrixf((const float*)proj);
  glMatrixMode(GL_MODELVIEW);
  glLoadIdentity();
  glMultMatrixf((const float*)view);

  glEnable(GL_DEPTH_TEST);
  glClearDepth(1.0f);
  glColor3f(0.05f, 0.07f, 0.10f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  glDisable(GL_BLEND);

  draw_axes(scene);
  draw_grid(scene);
  draw_connections(scene);
  draw_nodes(scene);

  // Mouse/node selection reads current frame (rendered above) - selection is
  // committed by pick_node() when the user acts, using the same projection.
  return true;
}

void SpatialRenderer::draw_axes(const Scene& scene) {
  const float origin[3] = {0, 0, 0};
  const float axes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  glPushMatrix();
  glColor3f(0.15f, 0.45f, 0.85f);
  glLineWidth(1.0f);
  for (int i = 0; i < 3; ++i) {
    float line[6];
    for (int k = 0; k < 3; ++k) {
      line[2 * k] = origin[0];
      line[2 * k + 1] = origin[1];
      line[2 * k + 2] = origin[2];
      line[2 * k + 3] = origin[0];
      line[2 * k + 4] = axes[i][k];
      line[2 * k + 5] = 0.0f;
    }
    glBegin(GL_LINES);
    glVertex3fv(line);
    glVertex3fv(line + 3);
    glEnd();
  }
  glPopMatrix();
}

void SpatialRenderer::draw_grid(const Scene& scene) {
  double min_x = scene.bounds_min_x();
  double max_x = scene.bounds_max_x();
  double min_y = scene.bounds_min_y();
  double max_y = scene.bounds_max_y();
  if (std::isnan(min_x) || std::isnan(max_x)) {
    min_x = 0;
    max_x = 10;
  }
  if (std::isnan(min_y) || std::isnan(max_y)) {
    min_y = 0;
    max_y = 10;
  }
  if (max_x < min_x) max_x = min_x + 1;
  if (max_y < min_y) max_y = min_y + 1;
  const int step = std::min<int>(1, static_cast<int>(std::max(1.0, (max_x - min_x) / 10.0)));
  glPushMatrix();
  glColor3f(0.55f, 0.65f, 0.50f);
  glLineWidth(0.8f);
  for (double gx = min_x; gx <= max_x; gx += step) {
    float line[6];
    for (int k = 0; k < 3; ++k) {
      line[2 * k] = origin_z0(gx);
      line[2 * k + 1] = origin_y0(gx);
      line[2 * k + 2] = 0.0f;
      line[2 * k + 3] = origin_z0(gx);
      line[2 * k + 4] = 0.0f;
      line[2 * k + 5] = 0.0f;
    }
    // x-direction lines
    for (int y = 0; y < 3; ++y) {
      float line2[6];
      line2[2 * 0] = origin_x0(y);
      line2[2 * 1] = origin_y0(y);
      line2[2 * 2] = 0.0f;
      line2[2 * 3] = origin_x0(y);
      line2[2 * 4] = origin_z0(gx);
      line2[2 * 5] = 0.0f;
      glBegin(GL_LINES);
      glVertex3fv(line2);
      glVertex3fv(line2 + 3);
      glEnd();
    }
  }
  glPopMatrix();
}

void SpatialRenderer::draw_connections(const Scene& scene) {
  glPushMatrix();
  glColor3f(0.90f, 0.85f, 0.60f);
  glLineWidth(1.5f);
  for (const auto& c : scene.connections()) {
    float a[3] = {0, 0, 0};
    float b[3] = {0, 0, 0};
    auto* n1 = &scene.nodes()[static_cast<size_t>(c.first)];
    auto* n2 = &scene.nodes()[static_cast<size_t>(c.second)];
    if (n1 == nullptr || n2 == nullptr) continue;
    a[0] = n1->spec.position[0];
    a[1] = n1->spec.position[1];
    a[2] = n1->spec.position[2];
    b[0] = n2->spec.position[0];
    b[1] = n2->spec.position[1];
    b[2] = n2->spec.position[2];
    float line[6];
    for (int k = 0; k < 3; ++k) {
      line[2 * k] = a[0];
      line[2 * k + 1] = a[1];
      line[2 * k + 2] = a[2];
      line[2 * k + 3] = b[0];
      line[2 * k + 4] = b[1];
      line[2 * k + 5] = b[2];
    }
    glBegin(GL_LINES);
    glVertex3fv(line);
    glEnd();
  }
  glPopMatrix();
}

void SpatialRenderer::draw_nodes(const Scene& scene) {
  glPushMatrix();
  glColor3f(0.05f, 0.55f, 0.95f);
  glPointSize(4.0f);
  for (const auto& n : scene.nodes()) {
    if (!n.spec.visible) continue;
    float pos[3] = {n.spec.position[0], n.spec.position[1], n.spec.position[2]};
    if (n.spec.scale[0] == 1 && n.spec.scale[1] == 1 && n.spec.scale[2] == 1) {
      pos[0] = pos[0] * 1.0f;
      pos[1] = pos[1] * 1.0f;
      pos[2] = pos[2] * 1.0f;
    }
    float line[3];
    line[0] = pos[0] * n.spec.scale[0];
    line[1] = pos[1] * n.spec.scale[1];
    line[2] = pos[2] * n.spec.scale[2];
    glBegin(GL_POINTS);
    glVertex3f(line[0], line[1], line[2]);
    glEnd();
    // Selection ring.
    if (n.spec.selected) {
      glColor3f(1.0f, 0.60f, 0.20f);
      glPointSize(8.0f);
      glBegin(GL_POINTS);
      glVertex3f(line[0], line[1], line[2]);
      glEnd();
      glPointSize(4.0f);
    }
  }
  glPopMatrix();
}

bool SpatialRenderer::pick_node(float ndc_x, float ndc_y) {
  if (!initialized_) return false;
  Display* dpy = display_.display();
  glXMakeCurrent(dpy, glXGetCurrentDrawable(), context_.glx_context());
  Camera probe = camera_;
  float view[16] = {0};
  float proj[16] = {0};
  probe.update_view();
  probe.update_projection();
  for (int i = 0; i < 16; ++i) view[i] = probe.view_buffer()[i];
  for (int i = 0; i < 16; ++i) proj[i] = probe.projection_buffer()[i];

  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  glMultMatrixf((const float*)proj);
  glMatrixMode(GL_MODELVIEW);
  glLoadIdentity();
  glMultMatrixf((const float*)view);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  glEnable(GL_DEPTH_TEST);
  glClearDepth(1.0f);
  glDisable(GL_BLEND);
  draw_axes(scene_);
  draw_nodes(scene_);
  // Project each node to NDC and pick the nearest to the screen point.
  double best = 1e30;
  std::string best_id_str;
  for (size_t i = 0; i < scene_.nodes().size(); ++i) {
    const float pos[3] = {scene_.nodes()[i].spec.position[0],
                          scene_.nodes()[i].spec.position[1],
                          scene_.nodes()[i].spec.position[2]};
    float clip[3];
    float w = transform_point(proj, pos[0], pos[1], pos[2], clip);
    if (w == 0.0f) continue;
    clip[0] /= w;
    clip[1] /= w;
    clip[2] /= w;
    float ndc[3] = {clip[0], clip[1], clip[2]};
    const double dist =
        (ndc[0] - ndc_x) * (ndc[0] - ndc_x) + (ndc[1] - ndc_y) * (ndc[1] - ndc_y);
    if (dist < best) {
      best = dist;
      best_id_str = scene_.nodes()[i].spec.id;
    }
  }
  if (!best_id_str.empty()) {
    scene_.select_node_by_id(best_id_str, true);
    return true;
  }
  return false;
}

void SpatialRenderer::resize(int width, int height) {
  if (!initialized_) return;
  // The GLX context mapping stays on the existing window; resizing is a
  // no-op here since the context is window-agnostic. Future integration can
  // remap the GLX drawable to the new X window geometry.
  (void)width;
  (void)height;
}

void SpatialRenderer::release() {
  if (initialized_) {
    context_.release();
    if (window_ != 0) {
      Display* dpy = display_.display();
      XDestroyWindow(dpy, window_);
      window_ = 0;
    }
    initialized_ = false;
  }
}

}  // namespace loom::graphics3d
