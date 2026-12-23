#include "loom/schedule/builtin_workers.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <poll.h>
#include <sstream>
#include <thread>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "loom/schedule/scheduler.h"

namespace loom::schedule {

namespace {

bool has_shell_metacharacters(const std::string& value) {
  return value.find_first_of(";|$`&<>(){}[]*?~\n\r") != std::string::npos;
}

bool allowed_command(const std::string& command,
                     const std::vector<std::string>& args) {
  static const std::map<std::string, std::vector<std::string>> kAllowed = {
      {"pwd", {}},
      {"date", {"+%Y-%m-%d", "+%H:%M:%S", "+%s"}},
      {"uname", {"-a", "-s", "-r", "-m"}},
      {"free", {"-h", "-m", "-g"}},
      {"df", {"-h", "-H", "-T", "--total"}},
      {"ls", {"-l", "-a", "-h", "-la", "-lh"}},
      {"du", {"-h", "--max-depth=1", "-s"}},
  };
  const auto it = kAllowed.find(command);
  if (it == kAllowed.end()) {
    return false;
  }
  for (const auto& arg : args) {
    if (has_shell_metacharacters(arg)) {
      return false;
    }
    if (arg == "..") {
      return false;
    }
    if (!it->second.empty() && arg.size() > 0 && arg[0] == '-' &&
        std::find(it->second.begin(), it->second.end(), arg) ==
            it->second.end()) {
      return false;
    }
  }
  return true;
}

std::vector<std::string> split_words(const std::string& text) {
  std::vector<std::string> words;
  std::istringstream stream(text);
  std::string word;
  while (stream >> word) {
    words.push_back(word);
  }
  return words;
}

WorkerResult run_command(const std::string& command,
                         const std::vector<std::string>& args,
                         WorkerContext& context, int64_t timeout_ms) {
  if (!allowed_command(command, args)) {
    return {false, "", "command not allowed or invalid arguments", false};
  }
  int out_pipe[2] = {-1, -1};
  int err_pipe[2] = {-1, -1};
  if (::pipe(out_pipe) != 0 || ::pipe(err_pipe) != 0) {
    if (out_pipe[0] >= 0) ::close(out_pipe[0]);
    if (out_pipe[1] >= 0) ::close(out_pipe[1]);
    if (err_pipe[0] >= 0) ::close(err_pipe[0]);
    if (err_pipe[1] >= 0) ::close(err_pipe[1]);
    return {false, "", std::string("pipe failed: ") + std::strerror(errno),
            true};
  }
  const pid_t pid = ::fork();
  if (pid < 0) {
    ::close(out_pipe[0]); ::close(out_pipe[1]);
    ::close(err_pipe[0]); ::close(err_pipe[1]);
    return {false, "", std::string("fork failed: ") + std::strerror(errno),
            true};
  }
  if (pid == 0) {
    ::setpgid(0, 0);
    ::dup2(out_pipe[1], STDOUT_FILENO);
    ::dup2(err_pipe[1], STDERR_FILENO);
    ::close(out_pipe[0]); ::close(out_pipe[1]);
    ::close(err_pipe[0]); ::close(err_pipe[1]);
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(command.c_str()));
    for (const auto& arg : args) {
      argv.push_back(const_cast<char*>(arg.c_str()));
    }
    argv.push_back(nullptr);
    ::execvp(command.c_str(), argv.data());
    ::_exit(127);
  }
  ::close(out_pipe[1]);
  ::close(err_pipe[1]);
  std::string output;
  std::string error;
  std::array<pollfd, 2> fds = {};
  fds[0].fd = out_pipe[0];
  fds[0].events = POLLIN;
  fds[1].fd = err_pipe[0];
  fds[1].events = POLLIN;
  const auto begin = std::chrono::steady_clock::now();
  bool timed_out = false;
  while (fds[0].fd >= 0 || fds[1].fd >= 0) {
    if (context.cancelled.load()) {
      ::kill(-pid, SIGTERM);
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      ::kill(-pid, SIGKILL);
      int status = 0;
      ::waitpid(pid, &status, 0);
      ::close(out_pipe[0]); ::close(err_pipe[0]);
      return {false, output, "cancelled", false};
    }
    int timeout = 50;
    if (timeout_ms > 0) {
      const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - begin)
                               .count();
      if (elapsed >= timeout_ms) {
        timed_out = true;
        break;
      }
      timeout = static_cast<int>(std::min<int64_t>(50, timeout_ms - elapsed));
    }
    const int ready = ::poll(fds.data(), fds.size(), timeout);
    if (ready < 0 && errno != EINTR) {
      break;
    }
    for (auto& fd : fds) {
      if (fd.fd < 0 || !(fd.revents & (POLLIN | POLLHUP | POLLERR))) {
        continue;
      }
      char buffer[4096];
      const ssize_t count = ::read(fd.fd, buffer, sizeof(buffer) - 1);
      if (count > 0) {
        buffer[count] = '\0';
        if (fd.fd == out_pipe[0]) output += buffer;
        else error += buffer;
      } else if (count == 0 || (count < 0 && errno != EINTR)) {
        ::close(fd.fd);
        fd.fd = -1;
      }
    }
  }
  if (timed_out) {
    ::kill(-pid, SIGTERM);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    ::kill(-pid, SIGKILL);
  }
  int status = 0;
  ::waitpid(pid, &status, 0);
  ::close(out_pipe[0]);
  ::close(err_pipe[0]);
  if (timed_out) {
    return {false, output, "command timeout", false};
  }
  const bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
  return {ok, output, ok ? "" : (error.empty() ? "command failed" : error),
          false};
}

}  // namespace

class CommandWorker final : public Worker {
 public:
  explicit CommandWorker(const ExecutionRequest& request) {
    auto it = request.parameters.find("command");
    if (it != request.parameters.end()) {
      command_ = it->second;
    }
    it = request.parameters.find("args");
    if (it != request.parameters.end()) {
      args_ = split_words(it->second);
    }
    if (command_.empty()) {
      const auto words = split_words(request.request_text);
      if (!words.empty()) {
        command_ = words.front();
        args_.assign(words.begin() + 1, words.end());
      }
    }
    timeout_ms_ = request.timeout_ms;
  }

  std::string name() const override { return "command_execution"; }

  WorkerResult execute(WorkerContext& context) override {
    if (command_.empty()) {
      return {false, "", "command missing", false};
    }
    return run_command(command_, args_, context, timeout_ms_);
  }

 private:
  std::string command_;
  std::vector<std::string> args_;
  int64_t timeout_ms_ = 0;
};

class DocumentWorker final : public Worker {
 public:
  explicit DocumentWorker(const ExecutionRequest& request) {
    auto it = request.parameters.find("action");
    if (it != request.parameters.end()) action_ = it->second;
    it = request.parameters.find("path");
    if (it != request.parameters.end()) path_ = it->second;
    if (path_.empty()) {
      const auto words = split_words(request.request_text);
      if (!words.empty()) path_ = words.back();
    }
  }

  std::string name() const override { return "document_operation"; }

  WorkerResult execute(WorkerContext& context) override {
    if (context.cancelled.load()) return {false, "", "cancelled", false};
    if (action_ != "open" && action_ != "read") {
      return {false, "", "unsupported document action: " + action_, false};
    }
    if (path_.empty()) return {false, "", "document path missing", false};
    std::ifstream input(path_, std::ios::binary);
    if (!input) return {false, "", "cannot open document: " + path_, false};
    std::ostringstream content;
    content << input.rdbuf();
    return {true, content.str(), "", false};
  }

 private:
  std::string action_ = "read";
  std::string path_;
};

class ApplicationActionWorker final : public Worker {
 public:
  ApplicationActionWorker(const ExecutionRequest& request,
                          ApplicationActionCallback callback)
      : request_(request), callback_(std::move(callback)) {}

  std::string name() const override { return "application_action"; }

  WorkerResult execute(WorkerContext& context) override {
    if (context.cancelled.load()) return {false, "", "cancelled", false};
    if (!callback_) return {false, "", "application runtime unavailable", false};
    std::string action = "launch";
    auto it = request_.parameters.find("action");
    if (it != request_.parameters.end()) action = it->second;
    std::string application_id;
    it = request_.parameters.find("application_id");
    if (it != request_.parameters.end()) application_id = it->second;
    if (application_id.empty()) {
      it = request_.parameters.find("app");
      if (it != request_.parameters.end()) application_id = it->second;
    }
    std::vector<std::string> args;
    it = request_.parameters.find("args");
    if (it != request_.parameters.end()) args = split_words(it->second);
    std::vector<std::pair<std::string, std::string>> env;
    it = request_.parameters.find("env");
    if (it != request_.parameters.end()) {
      for (const auto& pair : split_words(it->second)) {
        const auto equals = pair.find('=');
        if (equals != std::string::npos) {
          env.emplace_back(pair.substr(0, equals), pair.substr(equals + 1));
        }
      }
    }
    return callback_(action, application_id, args, env);
  }

 private:
  ExecutionRequest request_;
  ApplicationActionCallback callback_;
};

std::unique_ptr<Worker> make_command_worker(const ExecutionRequest& request) {
  return std::make_unique<CommandWorker>(request);
}

std::unique_ptr<Worker> make_document_worker(const ExecutionRequest& request) {
  return std::make_unique<DocumentWorker>(request);
}

std::unique_ptr<Worker> make_application_worker(
    const ExecutionRequest& request, ApplicationActionCallback callback) {
  return std::make_unique<ApplicationActionWorker>(request,
                                                    std::move(callback));
}

}  // namespace loom::schedule
