#include "loom/graphics3d/camera.h"

#include <cmath>
#include <vector>

namespace loom::graphics3d {

namespace {

Matrix4 identity() {
  Matrix4 out{};
  for (int i = 0; i < 4; ++i) {
    out.m[4 * i + i] = 1.0f;
  }
  return out;
}

}  // namespace

Matrix4 perspective(float fov_deg, float aspect, float near, float far) {
  Matrix4 m{};
  const float half_tan = std::tan(fov_deg * static_cast<float>(M_PI) / 360.0f);
  if (half_tan <= 0.0f || aspect <= 0.0f || far <= near) {
    return m;
  }
  const float focal = 1.0f / half_tan;
  const float range = far - near;
  m.m[0] = focal / aspect;
  m.m[5] = focal;
  m.m[10] = -(far + near) / range;
  m.m[11] = -1.0f;
  m.m[14] = -(2.0f * far * near) / range;
  return m;
}

Matrix4 look_at(const float eye[3], const float center[3], const float up[3]) {
  float forward[3] = {center[0] - eye[0], center[1] - eye[1],
                      center[2] - eye[2]};
  float length = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] +
                           forward[2] * forward[2]);
  if (length == 0.0f) {
    return identity();
  }
  forward[0] /= length;
  forward[1] /= length;
  forward[2] /= length;

  float right[3] = {up[1] * forward[2] - up[2] * forward[1],
                    up[2] * forward[0] - up[0] * forward[2],
                    up[0] * forward[1] - up[1] * forward[0]};
  length = std::sqrt(right[0] * right[0] + right[1] * right[1] +
                     right[2] * right[2]);
  if (length == 0.0f) {
    return identity();
  }
  right[0] /= length;
  right[1] /= length;
  right[2] /= length;

  const float down[3] = {forward[1] * right[2] - forward[2] * right[1],
                         forward[2] * right[0] - forward[0] * right[2],
                         forward[0] * right[1] - forward[1] * right[0]};

  Matrix4 m = identity();
  m.m[0] = right[0];
  m.m[1] = down[0];
  m.m[2] = -forward[0];
  m.m[4] = right[1];
  m.m[5] = down[1];
  m.m[6] = -forward[1];
  m.m[8] = right[2];
  m.m[9] = down[2];
  m.m[10] = -forward[2];
  m.m[12] = -(right[0] * eye[0] + right[1] * eye[1] + right[2] * eye[2]);
  m.m[13] = -(down[0] * eye[0] + down[1] * eye[1] + down[2] * eye[2]);
  m.m[14] = forward[0] * eye[0] + forward[1] * eye[1] + forward[2] * eye[2];
  return m;
}

Camera::Camera() {
  view_buffer_.resize(view_buffer_size);
  projection_buffer_.resize(projection_buffer_size);
  position_ = {0.0f, 0.0f, 5.0f};
  target_ = {0.0f, 0.0f, 0.0f};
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
  if (position.size() == 3) {
    position_ = position;
  }
}
void Camera::set_target(const std::vector<float>& target) {
  if (target.size() == 3) {
    target_ = target;
  }
}
void Camera::orbit(double theta_x, double theta_y) {
  orbit_theta_x_ = theta_x;
  orbit_theta_y_ = theta_y;
  const double yaw = theta_y;
  const double pitch = theta_x;
  const double dir_x = std::cos(yaw) * std::sin(pitch);
  const double dir_y = std::sin(yaw);
  const double dir_z = std::cos(yaw) * std::cos(pitch);
  const double radius = orbit_radius_ * zoom_;
  position_ = {static_cast<float>(target_[0] + dir_x * radius + pan_x_),
               static_cast<float>(target_[1] + dir_y * radius + pan_y_),
               static_cast<float>(target_[2] + dir_z * radius + pan_z_)};
}
void Camera::pan(double dx, double dz) {
  pan_x_ += dx;
  pan_z_ += dz;
  orbit(orbit_theta_x_, orbit_theta_y_);
}
void Camera::zoom(double factor) {
  zoom_ *= factor;
  orbit(orbit_theta_x_, orbit_theta_y_);
}
void Camera::look_at(double eye_x, double eye_y, double eye_z) {
  position_ = {static_cast<float>(eye_x), static_cast<float>(eye_y),
               static_cast<float>(eye_z)};
  target_ = {0.0f, 0.0f, 0.0f};
}

void Camera::set_aspect(float aspect) {
  if (aspect > 0.0f) {
    aspect_ = aspect;
  }
}

void Camera::set_fov_deg(float fov_deg) {
  if (fov_deg > 1.0f && fov_deg < 179.0f) {
    fov_deg_ = fov_deg;
  }
}

std::vector<float>& Camera::view_matrix() { return view_buffer_; }
std::vector<float>& Camera::projection_matrix() { return projection_buffer_; }

void Camera::update_view() {
  if (position_.size() != 3 || target_.size() != 3) {
    position_ = {0.0f, 0.0f, 5.0f};
    target_ = {0.0f, 0.0f, 0.0f};
  }
  const float up[3] = {0.0f, 1.0f, 0.0f};
  const Matrix4 view =
      loom::graphics3d::look_at(position_.data(), target_.data(), up);
  view_buffer_.resize(view_buffer_size);
  for (int i = 0; i < 16; ++i) {
    view_buffer_[i] = view.m[i];
  }
}

void Camera::update_projection() {
  const Matrix4 proj = perspective(fov_deg_, aspect_, 0.1f, 100.0f);
  projection_buffer_.resize(projection_buffer_size);
  for (int i = 0; i < 16; ++i) {
    projection_buffer_[i] = proj.m[i];
  }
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
  position_ = {0.0f, 0.0f, 5.0f};
  target_ = {0.0f, 0.0f, 0.0f};
  update_view();
  update_projection();
}

}  // namespace loom::graphics3d
