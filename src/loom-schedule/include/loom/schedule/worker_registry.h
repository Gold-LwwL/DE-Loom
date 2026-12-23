#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "loom/schedule/worker.h"

namespace loom::task {
struct Task;
}

namespace loom::schedule {

struct ExecutionRequest;

struct RegisteredWorkerCapability {
  std::string execution_type;
  std::string name;
  std::string version;
  std::string description;
  std::vector<std::string> actions;
};

// Unified execution-type registry. Factories are injected by the runtime so
// the scheduler never needs to know about object, application or command
// implementation details.
class WorkerRegistry {
 public:
  using Factory = std::function<std::unique_ptr<Worker>(
      const ExecutionRequest&, const loom::task::Task&)>;
  using EventSink = std::function<void(const std::string&, const std::string&)>;

  bool register_worker(const std::string& execution_type, Factory factory,
                       RegisteredWorkerCapability capability);
  bool unregister_worker(const std::string& execution_type);
  bool has_worker(const std::string& execution_type) const;
  std::unique_ptr<Worker> create(const ExecutionRequest& request,
                                 const loom::task::Task& task) const;
  std::vector<RegisteredWorkerCapability> capabilities() const;
  std::vector<std::string> execution_types() const;
  void set_event_sink(EventSink sink);

 private:
  struct Entry {
    Factory factory;
    RegisteredWorkerCapability capability;
  };
  mutable std::mutex mutex_;
  std::vector<std::pair<std::string, Entry>> workers_;
  EventSink event_sink_;
};

}  // namespace loom::schedule
