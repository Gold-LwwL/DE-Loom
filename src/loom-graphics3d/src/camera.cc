#include "loom/graphics3d/camera.h"

#include <cmath>
#include <vector>

namespace loom::graphics3d {

namespace {

Matrix4 multiply(const Matrix4& a, const Matrix4& b) {
  Matrix4 out{};
  for (int c = 0; c < 4; ++c) {
    for (int r = 0; r < 4; ++r) {
      float sum = 0.0f;
      for (int k = 0; k < 4; ++k) {
        sum += a.m[4 * k + r] * b.m[4 * k + c];
      }
      out.m[4 * c + r] = sum;
    }
  }
  return out;
}

Matrix4 identity() {
  Matrix4 out{};
  for (int i = 0; i < 4; ++i) {
    out.m[4 * i + i] = 1.0f;
  }
  return out;
}

Matrix4 rot_x(float angle) {
  Matrix4 r = identity();
  const float c = std::cos(angle);
  const float s = std::sin(angle);
  r.m[5] = c;
  r.m[6] = -s;
  r.m[9] = s;
  r.m[10] = c;
  return r;
}

Matrix4 rot_y(float angle) {
  Matrix4 r = identity();
  const float c = std::cos(angle);
  const float s = std::sin(angle);
  r.m[0] = c;
  r.m[1] = -s;
  r.m[4] = s;
  r.m[5] = c;
  return r;
}

Matrix4 trans(float x, float y, float z) {
  Matrix4 r{};
  r.m[12] = -x;
  r.m[13] = -y;
  r.m[14] = -z;
  return r;
}

}  // namespace

Matrix4 perspective(float fov_deg, float aspect, float near, float far) {
  Matrix4 m{};
  const float half = std::atan2(std::tan(fov_deg * M_PI / 360.0), aspect) * 2.0f;
  const float range = far - near;
  float m11 = 1.0f / std::tan(half / 2.0f);
  m.m[5] = m11 * aspect;
  m.m[10] = (far + near) / range;
  m.m[11] = -1.0f;
  m.m[14] = 2.0f * far * near / range;
  return m;
}

Matrix4 look_at(const float eye[3], const float center[3], const float up[3]) {
  float fx = center[0] - eye[0];
  float fy = center[1] - eye[1];
  float fz = center[2] - eye[2];
  float len = std::sqrt(fx * fx + fy * fy + fz * fz);
  fx /= len;
  fy /= len;
  fz /= len;
  float rx = up[1] * fz - up[2] * fy;
  float ry = up[2] * fx - up[0] * fz;
  float rz = up[0] * fy - up[1] * fx;
  len = std::sqrt(rx * rx + ry * ry + rz * rz);
  rx /= len;
  ry /= len;
  rz /= len;
  float sx = fy * rz - fz * ry;
  float sy = fz * rx - fx * rz;
  float sz = fx * ry - fy * rx;

  Matrix4 m = identity();
  m.m[0] = sx;
  m.m[1] = sy;
  m.m[2] = sz;
  m.m[4] = rx;
  m.m[5] = ry;
  m.m[6] = rz;
  m.m[12] = -fx;
  m.m[13] = -fy;
  m.m[14] = -fz;
  return m;
}

Camera::Camera() {
  view_buffer_.resize(view_buffer_size);
  projection_buffer_.resize(projection_buffer_size);
  position_ = {0, 0, 5};
  target_ = {0, 0, 0};
  orbit_theta_x_ = 0.0;
  orbit_theta_y_ = 0.0;
  orbit_radius_ = 3.0;
  pan_x_ = 0.0;
  pan_y_ = 0.0;
  pan_z_ = 0.0;
  zoom_ = 1.0;
  fov_deg_ = 60.0f;
  aspect_ = 1.0f;
  update_view();
  update_projection();
}

void Camera::set_position(const std::vector<float>& position) {
  position_ = position;
}
void Camera::set_target(const std::vector<float>& target) {
  target_ = target;
}
void Camera::orbit(double theta_x, double theta_y) {
  orbit_theta_x_ = theta_x;
  orbit_theta_y_ = theta_y;
}
void Camera::pan(double dx, double dz) {
  pan_x_ += dx;
  pan_z_ += dz;
}
void Camera::zoom(double factor) {
  zoom_ *= factor;
}
void Camera::look_at(double eye_x, double eye_y, double eye_z) {
  look_at_x_ = eye_x;
  look_at_y_ = eye_y;
  look_at_z_ = eye_z;
  position_ = {eye_x, eye_y, eye_z};
  target_ = {0, 0, 0};
}

std::vector<float>& Camera::view_matrix() { return view_buffer_; }
std::vector<float>& Camera::projection_matrix() { return projection_buffer_; }

void Camera::update_view() {
  float eye[3] = {0.0f, 0.0f, 0.0f};
  const double yaw = orbit_theta_y_;
  const double pitch = orbit_theta_x_;
  double dir_x = std::cos(yaw) * std::sin(pitch);
  double dir_y = std::sin(yaw);
  double dir_z = std::cos(yaw) * std::cos(pitch);
  eye[0] = target_[0] + dir_x * orbit_radius_ + zoom_ * pan_x_;
  eye[1] = target_[1] + dir_y * orbit_radius_ + zoom_ * pan_y_;
  eye[2] = target_[2] + dir_z * orbit_radius_ + zoom_ * pan_z_;

  const Matrix4 rot = multiply(multiply(rot_x(pitch), rot_y(yaw)), identity());
  const Matrix4 translate_eye = trans(-eye[0], -eye[1], -eye[2]);
  Matrix4 view = multiply(translate_eye, rot);
  view_buffer_.resize(view_buffer_size);
  for (int i = 0; i < 16; ++i) view_buffer_[i] = view.m[i];
}

void Camera::update_projection() {
  const Matrix4 proj = perspective(fov_deg_, aspect_, 0.1f, 100.0f);
  projection_buffer_.resize(projection_buffer_size);
  for (int i = 0; i < 16; ++i) projection_buffer_[i] = proj.m[i];
}

void Camera::reset() {
  orbit_theta_x_ = 0.0;
  orbit_theta_y_ = 0.0;
  orbit_radius_ = 3.0;
  pan_x_ = 0.0;
  pan_y_ = 0.0;
  pan_z_ = 0.0;
  zoom_ = 1.0;
  fov_deg_ = 60.0f;
  aspect_ = 1.0f;
  position_ = {0, 0, 5};
  target_ = {0, 0, 0};
  update_view();
  update_projection();
}

}  // namespace loom::graphics3d
