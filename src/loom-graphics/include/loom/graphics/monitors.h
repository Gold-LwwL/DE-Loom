#pragma once

#include "loom/x11/display.h"

#include <string>
#include <vector>

namespace loom::graphics {

struct MonitorInfo {
  std::string name;
  int x = 0, y = 0, w = 0, h = 0;
  int refresh_hz = 0;
  bool primary = false;
};

// Repeating screen enumeration per docs/04 多屏/热插拔: detects added/removed
// outputs and reports the current master/slave role selection.
class Monitors {
 public:
  Monitors() = default;
  explicit Monitors(loom::x11::DisplayConnection& display);

  // Binds the monitor enumerator to the desktop display.
  void init(loom::x11::DisplayConnection& display) { display_ = &display; }

  // Enumerates XRR outputs, filters sane geometry, and reports changes
  // (added/removed) compared with the previous scan.
  struct ScanResult {
    std::vector<MonitorInfo> outputs;
    std::vector<std::string> added;
    std::vector<std::string> removed;
  };
  ScanResult scan();

  const std::vector<MonitorInfo>& outputs() const { return outputs_; }

  // Change detection exposed for tests / external probes.
  std::vector<std::string> detect_added(const std::vector<MonitorInfo>& outputs);
  std::vector<std::string> detect_removed(const std::vector<MonitorInfo>& outputs,
                                          const std::string& prev_names);
  void set_last_names(const std::string& names) { last_names_ = names; }

 private:
  static std::vector<std::string> names_of(const std::vector<MonitorInfo>& outputs);

  loom::x11::DisplayConnection* display_ = nullptr;
  std::vector<MonitorInfo> outputs_;
  std::string last_names_;
};

}  // namespace loom::graphics
