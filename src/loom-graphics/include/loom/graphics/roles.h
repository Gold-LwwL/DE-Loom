#pragma once

#include <string>

namespace loom::graphics {

// Display role model (docs/04 主从显示): one unified desktop on master screen;
// slaves mirror the master's view role.
enum class DisplayRole { Master, Slave };

// Selects the display role for a desktop session.
class DisplayRoles {
 public:
  DisplayRoles();
  DisplayRole role() const { return role_; }
  void set_role(DisplayRole role);

  // Master role: the unified desktop window runs on this display.
  bool is_master() const { return role_ == DisplayRole::Master; }
  // Slave role: a single role-specific window (mirror/monitor) runs; the
  // master desktop is not re-created independently.
  bool is_slave() const { return role_ == DisplayRole::Slave; }

 private:
  DisplayRole role_ = DisplayRole::Master;
};

}  // namespace loom::graphics
