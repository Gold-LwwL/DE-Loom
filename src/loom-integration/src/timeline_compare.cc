#include "loom/integration/timeline_compare.h"

#include <set>
#include <string>
#include <vector>

#include "loom/platform/event.h"

namespace loom::integration {

namespace {

std::set<std::string> type_set(const std::vector<loom::platform::EventEnvelope>& events) {
  std::set<std::string> out;
  for (const auto& e : events) {
    out.insert(e.event_type);
  }
  return out;
}

}  // namespace

TimelineDiff compare_timeline(
    const std::vector<loom::platform::EventEnvelope>& before,
    const std::vector<loom::platform::EventEnvelope>& after) {
  TimelineDiff diff;
  if (before.size() == after.size()) {
    diff.equal = true;
  }
  diff.added = static_cast<int>(after.size() - before.size());
  if (diff.added < 0) {
    diff.removed = -diff.added;
    diff.added = 0;
  }
  const auto before_types = type_set(before);
  const auto after_types = type_set(after);
  for (const auto& t : after_types) {
    if (!before_types.count(t)) {
      diff.changed++;
    }
  }
  return diff;
}

}  // namespace loom::integration