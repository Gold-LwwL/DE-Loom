#include "loom/integration/freebsd_probe.h"

#include <string>

namespace loom::integration {

bool probe_freebsd(FreebsdProbe& probe) {
  probe = FreebsdProbe{};
  // Linux path exists; FreeBSD-specific path does not.
  const bool is_freebsd = false;
  probe.available = is_freebsd;
  probe.kernel_version = is_freebsd ? "unknown" : "";
  probe.note = is_freebsd ? "freebsd detected" : "not freebsd";
  return is_freebsd;
}

}  // namespace loom::integration