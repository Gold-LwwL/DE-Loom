#pragma once

#include <string>

namespace loom::schedule {

// GPU resource manager capability probe (docs/09 §6: initial version reports
// capabilities; complex scheduling is P2+). Does not schedule GPU work.
struct GpuCapability {
  bool available = false;
  std::string name;      // e.g. Intel UHD / NVIDIA
  std::string driver;    // e.g. i915 / nvidia
  std::string driver_path;
};

class GpuResourceManager {
 public:
  GpuResourceManager() = default;

  // Probes the current GPU driver capabilities via Linux kernel drivers.
  // Returns false on I/O errors; otherwise the capability fields are filled.
  bool probe();

  const GpuCapability& capability() const { return capability_; }

 private:
  GpuCapability capability_;
};

}  // namespace loom::schedule
