#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "loom/interaction/operation.h"

namespace loom::interaction {

// One shortcut: keysym label -> operation template.
using ShortcutEntry = std::pair<std::string, Operation>;

// Context-scoped shortcut profiles with conflict detection (docs/06 shortcuts).
class ShortcutRegistry {
 public:
  ShortcutRegistry() = default;

  // Adds a profile for a context; duplicate keysym within a context are
  // recorded as conflicts.
  void add_profile(const std::string& context,
                   const std::vector<ShortcutEntry>& entries);

  // Resolves a context + keysym to an Operation of origin Shortcut. Returns
  // nullopt if the keysym is unknown in that context.
  std::optional<Operation> resolve(const std::string& context,
                                    const std::string& keysym) const;

  // Conflict keysyms (duplicate keysym per context), for visualization.
  std::vector<std::string>& conflicts() { return conflicts_; }
  const std::vector<std::string>& conflicts() const { return conflicts_; }

 private:
  struct Entry {
    std::string keysym;
    Operation op;
  };

  std::map<std::string, std::vector<Entry>> profiles_;
  std::vector<std::string> conflicts_;
};

}  // namespace loom::interaction
