#pragma once

#include <atomic>
#include <functional>
#include <string>

namespace loom::schedule {

// Worker capability and resource declaration (docs/09 §7).
struct WorkerCapability {
  std::string name;
  std::string version;
};

struct ResourceRequest {
  int cpu_units = 1;
  int gpu_units = 0;
};

struct WorkerContext {
  // Cooperative cancellation flag checked by the worker.
  std::atomic<bool> cancelled{false};
  // Scheduler hooks (progress/checkpoint/started) may be empty.
  std::function<void(int progress)> report_progress;
  std::function<void(const std::string& checkpoint)> checkpoint;
  std::function<void()> started;
};

struct WorkerResult {
  bool ok = false;
  std::string output;
  std::string error;
  // True when the worker cannot confirm whether an external side effect
  // happened (docs/12 §5): the scheduler must not blindly retry.
  bool side_effects_uncertain = false;
};

// Worker interface: executes the actual business task. The Scheduler only
// queues/cancels workers and records task state; it never contains business
// logic itself (docs/09 §8).
class Worker {
 public:
  virtual ~Worker() = default;

  virtual std::string name() const = 0;
  virtual ResourceRequest resources() const { return {}; }

  // Executes the task. Must check ctx.cancelled regularly.
  virtual WorkerResult execute(WorkerContext& ctx) = 0;

  // Optional external cancellation hook (e.g. terminate a child process).
  virtual bool cancel() { return false; }
};

}  // namespace loom::schedule