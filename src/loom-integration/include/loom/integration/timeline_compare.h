#pragma once

#include <vector>

#include "loom/platform/event.h"

namespace loom::integration {

// Compares two event windows for timeline/history diff (docs/10 §5).
struct TimelineDiff {
  bool equal = false;
  int added = 0;
  int removed = 0;
  int changed = 0;
};

// Compares events in [from_ms, to_ms] across two snapshots. Simplified
// comparison by event count and type set.
TimelineDiff compare_timeline(const std::vector<loom::platform::EventEnvelope>& before,
                               const std::vector<loom::platform::EventEnvelope>& after);

}  // namespace loom::integration