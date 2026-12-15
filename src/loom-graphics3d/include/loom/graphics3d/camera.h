#pragma once

#include <vector>

namespace loom::graphics3d {

// 4x4 column-major matrix in row-major float storage (16 floats).
struct Matrix4 {
  float m[16];

  static void fill(Matrix4& out, float v) {
    for (int i = 0; i < 16; ++i) out.m[i] = v;
  }

  Matrix4() { fill(*this, 0.0f); }
};

// Perspective projection matrix.
Matrix4 perspective(float fov_deg, float aspect, float near, float far);

// LookAt view matrix (camera->world).
Matrix4 look_at(const float eye[3], const float center[3], const float up[3]);

// Interactive camera state (world coordinates, camera control model).
class Camera {
 public:
  Camera();

  void set_position(const std::vector<float>& position);
  void set_target(const std::vector<float>& target);
  void orbit(double theta_x, double theta_y);
  void pan(double dx, double dz);
  void zoom(double factor);
  void look_at(double eye_x, double eye_y, double eye_z);

  void set_aspect(float aspect);
  void set_fov_deg(float fov_deg);

  float fov_deg() const { return fov_deg_; }
  float aspect() const { return aspect_; }

  // Recompute the view and projection matrices from the current state into
  // the buffers below (the GLX spatial renderer consumes them).
  void update_view();
  void update_projection();

  // Current view/projection matrices (mutated on update).
  std::vector<float>& view_matrix();
  std::vector<float>& projection_matrix();

  // Computed matrices exposed to the GLX spatial renderer.
  const std::vector<float>& view_buffer() const { return view_buffer_; }
  const std::vector<float>& projection_buffer() const { return projection_buffer_; }

  void reset();

 private:
  float fov_deg_ = 60.0f;
  float aspect_ = 1.0f;

  std::vector<float> view_buffer_;
  std::vector<float> projection_buffer_;

  std::vector<float>::size_type view_buffer_size = 16;
  std::vector<float>::size_type projection_buffer_size = 16;

  double orbit_theta_x_ = 0.0;
  double orbit_theta_y_ = 0.0;
  double orbit_radius_ = 3.0;
  double pan_x_ = 0.0;
  double pan_y_ = 0.0;
  double pan_z_ = 0.0;
  double zoom_ = 1.0;
  double look_at_x_ = 0.0;
  double look_at_y_ = 0.0;
  double look_at_z_ = 0.0;

  std::vector<float> position_;
  std::vector<float> target_;
};

}  // namespace loom::graphics3d
