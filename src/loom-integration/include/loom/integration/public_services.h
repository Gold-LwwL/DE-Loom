#pragma once

#include <string>
#include <vector>

namespace loom::integration {

// Public service capability report.
struct ServiceReport {
  std::string name;
  bool available = false;
  std::string version;
  std::string note;
};

// Probes public services (math, dictionary, etc.).
std::vector<ServiceReport> probe_public_services();

}  // namespace loom::integration