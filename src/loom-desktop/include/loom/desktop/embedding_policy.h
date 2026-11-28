#pragma once

#include <string>
#include <utility>
#include <vector>

#include <sys/types.h>

namespace loom::desktop {

// Records processes that Loom itself launched (embedded applications).
// On exit, only these PIDs are torn down by Loom: SIGTERM, then SIGKILL if
// they still exist. Loom never kills unrelated applications by name.
class EmbeddingPolicy {
 public:
  // Registers a launched process as owned by Loom.
  void register_started(const std::string& label, pid_t pid);

  // Terminates only the processes registered here. Returns the number of
  // processes that Loom actually signalled.
  int cleanup_own();

  // Diagnostic listing of owned processes (label + pid).
  std::vector<std::pair<std::string, pid_t>> owned_pids() const;

  // True if this pid was registered as owned by Loom.
  bool is_owned(pid_t pid) const;

 private:
  struct Owned {
    std::string label;
    pid_t pid;
  };

  std::vector<Owned> owned_;
};

}  // namespace loom::desktop
