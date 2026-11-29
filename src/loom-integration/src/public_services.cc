#include "loom/integration/public_services.h"

#include <cstdio>
#include <string>
#include <vector>

namespace loom::integration {

std::vector<ServiceReport> probe_public_services() {
  std::vector<ServiceReport> reports;
  ServiceReport math;
  math.name = "math";
  math.available = true;
  math.version = "libm";
  reports.push_back(math);
  ServiceReport dictionary;
  dictionary.name = "dictionary";
  dictionary.available = false;
  dictionary.note = "not available in this environment";
  reports.push_back(dictionary);
  return reports;
}

}  // namespace loom::integration