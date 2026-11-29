#include "loom/interaction/shortcuts.h"

#include <algorithm>

namespace loom::interaction {

void ShortcutRegistry::add_profile(const std::string& context,
                                   const std::vector<ShortcutEntry>& entries) {
  auto& profile = profiles_[context];
  for (const auto& [keysym, operation] : entries) {
    const bool duplicate =
        std::any_of(profile.begin(), profile.end(),
                    [&](const Entry& entry) { return entry.keysym == keysym; });
    if (duplicate) {
      conflicts_.push_back(context + ":" + keysym);
      continue;
    }
    profile.push_back(Entry{keysym, operation});
  }
}

std::optional<Operation> ShortcutRegistry::resolve(
    const std::string& context, const std::string& keysym) const {
  const auto it = profiles_.find(context);
  if (it == profiles_.end()) {
    return std::nullopt;
  }
  for (const auto& entry : it->second) {
    if (entry.keysym == keysym) {
      Operation op = entry.op;
      op.origin = OperationOrigin::Shortcut;
      op.context_id = context;
      if (op.requested_by.empty()) {
        op.requested_by = "user";
      }
      return op;
    }
  }
  return std::nullopt;
}

}  // namespace loom::interaction