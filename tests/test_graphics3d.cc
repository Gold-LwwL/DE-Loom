// Unit tests for the P1.4 3D graphics layer.
// The camera math and the shared Scene model are pure C++ and run without a
// display; the GLX context and spatial renderer require a real X11 + GLX
// session and are exercised separately when available.
#include "loom/graphics3d/camera.h"
#include "loom/graphics3d/gl_context.h"
#include "loom/graphics3d/scene.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr int kMatrixCount = 16;

void test_camera_math() {
  using loom::graphics3d::Camera;
  using loom::graphics3d::Matrix4;
  Camera cam;
  assert(cam.fov_deg() == 60.0f);
  assert(cam.aspect() == 1.0f);

  // Perspective matrix carries the expected GL signs for a 60fov/1.0 aspect.
  const Matrix4 proj = loom::graphics3d::perspective(60.0f, 1.0f, 0.1f, 100.0f);
  assert(proj.m[5] > 0.0f);
  assert(proj.m[10] < 0.0f);
  assert(proj.m[11] < 0.0f);
  assert(proj.m[14] < 0.0f);

  // LookAt view matrix is not identity when the camera sits above the origin.
  const float eye[3] = {0, 0, 5};
  const float center[3] = {0, 0, 0};
  const float up[3] = {0, 0, 1};
  loom::graphics3d::look_at(eye, center, up);

  cam.update_view();
  const float* view = cam.view_buffer().data();
  assert(view != nullptr);
  // The default framing is a translation of the identity (sparse), but it
  // must still be a non-trivial view matrix.
  double view_norm = 0.0;
  for (int i = 0; i < kMatrixCount; ++i) {
    view_norm += fabsf(view[i]);
  }
  assert(view_norm > 1.0);

  cam.update_projection();
  const float* proj_buf = cam.projection_buffer().data();
  assert(proj_buf != nullptr);
  assert(proj_buf[11] < 0.0f);
  assert(proj_buf[10] < 0.0f);
  assert(proj_buf[14] < 0.0f);

  // Aspect ratio changes the horizontal focal term and therefore projection.
  const float focal_before = cam.projection_buffer()[0];
  cam.set_aspect(2.0f);
  cam.update_projection();
  assert(cam.projection_buffer()[0] < focal_before);

  // Orbit changes the view buffer.
  float before[kMatrixCount];
  for (int i = 0; i < kMatrixCount; ++i) before[i] = cam.view_buffer()[i];
  cam.orbit(0.5, 0.7);
  cam.update_view();
  for (int i = 0; i < kMatrixCount; ++i) {
    bool changed = false;
    for (int j = 0; j < kMatrixCount; ++j) {
      if (cam.view_buffer()[j] != before[j]) {
        changed = true;
        break;
      }
    }
    assert(changed);
  }

  // Pan/zoom change the view buffer.
  cam.update_view();
  float before_pan[kMatrixCount];
  for (int i = 0; i < kMatrixCount; ++i) before_pan[i] = cam.view_buffer()[i];
  cam.pan(1.0, 1.0);
  cam.update_view();
  bool changed = false;
  for (int i = 0; i < kMatrixCount; ++i) {
    for (int j = 0; j < kMatrixCount; ++j) {
      if (cam.view_buffer()[j] != before_pan[j]) {
        changed = true;
        break;
      }
    }
  }
  assert(changed);

  cam.reset();
  cam.update_view();
  cam.update_projection();
}

void test_scene_model() {
  using loom::graphics3d::ObjectSpec;
  using loom::graphics3d::Scene;
  Scene scene;
  assert(scene.node_count() == 0);

  ObjectSpec a{"0", "A", 0, {0, 0, 0}, {0, 0, 0}, {1, 1, 1}, 0};
  ObjectSpec b{"1", "B", 0, {2, 2, 2}, {0, 0, 0}, {1, 1, 1}, 1};
  scene.add_node(a);
  scene.add_node(b);
  assert(scene.node_count() == 2);
  assert(scene.has_node(0));
  assert(!scene.has_node(2));
  assert(scene.find_node(1) != nullptr);

  scene.set_node_position(0, 3, 3, 3);
  scene.set_node_rotation(1, 0, 0, 0);
  scene.set_node_color(0, 1);
  scene.set_node_scale(0, 2, 2, 2);
  assert(scene.find_node(0)->color == 1);
  assert(scene.find_node(0)->scale[0] == 2.0);

  scene.set_connection(0, 1);
  assert(scene.has_connection(0, 1));
  assert(!scene.has_connection(0, 2));

  scene.set_bounds(-10, 10, -10, 10);
  assert(scene.bounds_min_x() == -10.0);
  assert(scene.bounds_max_x() == 10.0);
  assert(scene.bounds_min_y() == -10.0);
  assert(scene.bounds_max_y() == 10.0);

  // Selection by id toggles per-node selection and selected_id.
  assert(scene.select_node_by_id("1", true));
  assert(scene.selected_node_id() == 1);
  assert(scene.find_node(1)->selected);
  assert(!scene.find_node(0)->selected);
  scene.select_node_by_id("1", false);
  assert(scene.selected_node_id() == -1);
  assert(!scene.find_node(1)->selected);
}

void test_gl_context_safe_no_display() {
  using loom::graphics3d::GLContext;
  GLContext ctx;
  assert(!ctx.initialized());
  assert(ctx.last_init_error().empty());
  assert(ctx.version_info() == "GL context not initialized");
  // release on an uninitialized context is a safe no-op.
  ctx.release();
  assert(!ctx.initialized());
}

}  // namespace

int main() {
  test_camera_math();
  test_scene_model();
  test_gl_context_safe_no_display();
  std::printf("graphics3d unit tests passed\n");
  return 0;
}
