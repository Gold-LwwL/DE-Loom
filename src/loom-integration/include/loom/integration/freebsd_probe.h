#pragma once

#include <string>

namespace loom::integration {

// FreeBSD platform backend feasibility probe (docs/10 §6).
struct FreebsdProbe {
  bool available = false;
  std::string kernel_version;
  std::string note;
};

// Probes FreeBSD-specific paths and features. Returns false on non-FreeBSD.
bool probe_freebsd(FreebsdProbe& probe);

}  // namespace loom::integration