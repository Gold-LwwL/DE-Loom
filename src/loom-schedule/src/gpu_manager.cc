#include "loom/schedule/gpu_manager.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace loom::schedule {

namespace {

std::string read_first_line(const std::string& path) {
  std::ifstream in(path);
  std::string line;
  if (!std::getline(in, line)) {
    return {};
  }
  return line;
}

}  // namespace

bool GpuResourceManager::probe() {
  capability_ = GpuCapability{};
  namespace fs = std::filesystem;

  const std::string card = "/sys/class/drm/card0";
  std::error_code ec;
  if (!fs::exists(card, ec)) {
    return false;
  }
  capability_.available = true;

  // Driver name (e.g. i915) from the device symlink.
  const fs::path driver_link = fs::path(card) / "device" / "driver";
  if (fs::exists(driver_link, ec)) {
    capability_.driver_path = fs::read_symlink(driver_link, ec).string();
    const fs::path base = fs::path(capability_.driver_path).filename();
    capability_.driver = base.string();
  }

  // Device description from uevent (first line with DRIVER= or PRODUCT=).
  const std::string uevent = read_first_line(fs::path(card) / "device" / "uevent");
  if (!uevent.empty()) {
    capability_.name = uevent;
  }
  return true;
}

}  // namespace loom::schedule