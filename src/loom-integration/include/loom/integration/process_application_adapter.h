#pragma once

#include <map>
#include <string>
#include <vector>

#include "loom/integration/application_adapter.h"

namespace loom::integration {

// Owns a normal external process. GUI embedding is performed by the desktop
// X11 adapter; this adapter only manages process lifecycle and exit status.
class ProcessApplicationAdapter final : public ApplicationAdapter {
 public:
  ProcessApplicationAdapter(std::string application_id, std::string executable,
                            std::vector<std::string> default_args = {});

  std::string name() const override;
  ApplicationCapability capability() const override;
  bool start() override;
  bool start(const ApplicationLaunchSpec& spec) override;
  bool stop() override;
  bool stop(int timeout_ms) override;
  bool perform(const std::string& action) override;
  ApplicationState state() const override;
  pid_t pid() const override;
  uint64_t window_id() const override { return 0; }
  bool poll() override;

 private:
  std::string application_id_;
  std::string executable_;
  std::vector<std::string> default_args_;
  pid_t pid_ = 0;
  int exit_status_ = 0;
  ApplicationState state_ = ApplicationState::Registered;
};

}  // namespace loom::integration
