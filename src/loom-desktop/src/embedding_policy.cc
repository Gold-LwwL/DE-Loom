#include "loom/desktop/embedding_policy.h"

#include <cerrno>
#include <csignal>

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace loom::desktop {

void EmbeddingPolicy::register_started(const std::string& label, pid_t pid) {
  if (pid > 0) {
    owned_.push_back(Owned{label, pid});
  }
}

bool EmbeddingPolicy::is_owned(pid_t pid) const {
  for (const auto& o : owned_) {
    if (o.pid == pid) {
      return true;
    }
  }
  return false;
}

std::vector<std::pair<std::string, pid_t>> EmbeddingPolicy::owned_pids() const {
  std::vector<std::pair<std::string, pid_t>> out;
  out.reserve(owned_.size());
  for (const auto& o : owned_) {
    out.emplace_back(o.label, o.pid);
  }
  return out;
}

int EmbeddingPolicy::cleanup_own() {
  int signalled = 0;
  for (const auto& o : owned_) {
    // Check whether the process still exists before signalling, so a
    // already-exited child is not reported as killed.
    pid_t probe = ::waitpid(o.pid, nullptr, WNOHANG);
    if (probe == o.pid) {
      continue;  // already reaped, nothing to do
    }

    if (::kill(o.pid, SIGTERM) == 0) {
      ++signalled;
    } else if (errno == ESRCH) {
      continue;  // gone
    }

    // Give it a short grace period, then SIGKILL if still alive.
    for (int i = 0; i < 20; ++i) {
      const pid_t r = ::waitpid(o.pid, nullptr, WNOHANG);
      if (r == o.pid) {
        break;
      }
      ::usleep(50 * 1000);
    }
    const pid_t alive = ::kill(o.pid, 0);
    if (alive == 0 || errno != ESRCH) {
      ::kill(o.pid, SIGKILL);
      ::waitpid(o.pid, nullptr, WNOHANG);
    }
  }
  owned_.clear();
  return signalled;
}

}  // namespace loom::desktop
