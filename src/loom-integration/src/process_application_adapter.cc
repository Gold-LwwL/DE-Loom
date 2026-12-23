#include "loom/integration/process_application_adapter.h"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace loom::integration {

ProcessApplicationAdapter::ProcessApplicationAdapter(
    std::string application_id, std::string executable,
    std::vector<std::string> default_args)
    : application_id_(std::move(application_id)),
      executable_(std::move(executable)),
      default_args_(std::move(default_args)) {}

std::string ProcessApplicationAdapter::name() const { return application_id_; }

ApplicationCapability ProcessApplicationAdapter::capability() const {
  return {application_id_, "1.0", {"launch", "close", "inspect_process"}};
}

bool ProcessApplicationAdapter::start() {
  return start(ApplicationLaunchSpec{});
}

bool ProcessApplicationAdapter::start(const ApplicationLaunchSpec& spec) {
  if (pid_ > 0) {
    return poll();
  }
  const pid_t pid = ::fork();
  if (pid < 0) {
    state_ = ApplicationState::Crashed;
    return false;
  }
  if (pid == 0) {
    for (const auto& [key, value] : spec.env) {
      ::setenv(key.c_str(), value.c_str(), 1);
    }
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(executable_.c_str()));
    for (const auto& arg : default_args_) {
      argv.push_back(const_cast<char*>(arg.c_str()));
    }
    for (const auto& arg : spec.args) {
      argv.push_back(const_cast<char*>(arg.c_str()));
    }
    argv.push_back(nullptr);
    ::execvp(executable_.c_str(), argv.data());
    ::_exit(127);
  }
  pid_ = pid;
  state_ = ApplicationState::Running;
  return true;
}

bool ProcessApplicationAdapter::stop() { return stop(1000); }

bool ProcessApplicationAdapter::stop(int timeout_ms) {
  if (pid_ <= 0) {
    state_ = ApplicationState::Stopped;
    return true;
  }
  ::kill(pid_, SIGTERM);
  const auto begin = std::chrono::steady_clock::now();
  while (std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - begin)
             .count() < timeout_ms) {
    int status = 0;
    const pid_t result = ::waitpid(pid_, &status, WNOHANG);
    if (result == pid_) {
      exit_status_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128;
      pid_ = 0;
      state_ = ApplicationState::Stopped;
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ::kill(pid_, SIGKILL);
  int status = 0;
  ::waitpid(pid_, &status, 0);
  exit_status_ = 128 + SIGKILL;
  pid_ = 0;
  state_ = ApplicationState::Stopped;
  return true;
}

bool ProcessApplicationAdapter::perform(const std::string& action) {
  return action == "inspect_process" && pid_ > 0;
}

ApplicationState ProcessApplicationAdapter::state() const { return state_; }

pid_t ProcessApplicationAdapter::pid() const { return pid_; }

bool ProcessApplicationAdapter::poll() {
  if (pid_ <= 0) {
    return state_ != ApplicationState::Crashed;
  }
  int status = 0;
  const pid_t result = ::waitpid(pid_, &status, WNOHANG);
  if (result == 0) {
    return true;
  }
  if (result == pid_) {
    exit_status_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128;
    pid_ = 0;
    state_ = exit_status_ == 0 ? ApplicationState::Stopped
                               : ApplicationState::Crashed;
  }
  return true;
}

}  // namespace loom::integration
