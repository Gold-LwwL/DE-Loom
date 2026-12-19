#pragma once

#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

#include "loom/schedule/worker.h"

namespace loom::schedule {

// Minimal bounded-concurrency worker pool (scheduler's execution backend).
// Limits concurrent running workers to max_concurrent (CPU budget concept).
class WorkerPool {
 public:
  explicit WorkerPool(int max_concurrent);
  ~WorkerPool();

  WorkerPool(const WorkerPool&) = delete;
  WorkerPool& operator=(const WorkerPool&) = delete;

  // Submits a worker job to a worker thread; blocks until it completes.
  std::future<WorkerResult> submit(std::unique_ptr<Worker> worker);
  std::future<WorkerResult> submit(std::unique_ptr<Worker> worker,
                                   std::shared_ptr<WorkerContext> context);

  int max_concurrent() const { return max_concurrent_; }

 private:
  struct Job {
    std::unique_ptr<Worker> worker;
    std::shared_ptr<WorkerContext> context;
    std::promise<WorkerResult> promise;
  };

  void worker_loop();

  mutable std::mutex mutex_;
  std::condition_variable not_ready_;
  std::condition_variable ready_;
  std::deque<Job> jobs_;
  std::vector<std::thread> threads_;
  int max_concurrent_;
  bool stopping_ = false;
};

}  // namespace loom::schedule
