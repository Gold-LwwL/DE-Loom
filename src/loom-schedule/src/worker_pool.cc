#include "loom/schedule/worker_pool.h"

#include <utility>

namespace loom::schedule {

WorkerPool::WorkerPool(int max_concurrent)
    : max_concurrent_(max_concurrent < 1 ? 1 : max_concurrent) {
  for (int i = 0; i < max_concurrent_; ++i) {
    threads_.emplace_back([this]() { worker_loop(); });
  }
}

WorkerPool::~WorkerPool() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  ready_.notify_all();
  for (auto& thread : threads_) {
    if (thread.joinable()) {
      thread.join();
    }
  }
}

std::future<WorkerResult> WorkerPool::submit(std::unique_ptr<Worker> worker) {
  return submit(std::move(worker), nullptr);
}

std::future<WorkerResult> WorkerPool::submit(
    std::unique_ptr<Worker> worker, std::shared_ptr<WorkerContext> context) {
  std::future<WorkerResult> future;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    Job job;
    job.worker = std::move(worker);
    job.context = std::move(context);
    future = job.promise.get_future();
    jobs_.push_back(std::move(job));
  }
  ready_.notify_one();
  return future;
}

void WorkerPool::worker_loop() {
  while (true) {
    Job job;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      ready_.wait(lock, [this]() { return stopping_ || !jobs_.empty(); });
      if (stopping_ && jobs_.empty()) {
        return;
      }
      job = std::move(jobs_.front());
      jobs_.pop_front();
    }
    // Jobs are executed one per thread; cancellation is cooperative.
    WorkerResult result;
    try {
      if (job.context != nullptr) {
        if (job.context->started) {
          job.context->started();
        }
        result = job.worker->execute(*job.context);
      } else {
        WorkerContext context;
        if (context.started) {
          context.started();
        }
        result = job.worker->execute(context);
      }
    } catch (const std::exception& error) {
      result.ok = false;
      result.error = std::string("worker exception: ") + error.what();
      result.side_effects_uncertain = true;
    } catch (...) {
      result.ok = false;
      result.error = "worker unknown exception";
      result.side_effects_uncertain = true;
    }
    job.promise.set_value(std::move(result));
  }
}

}  // namespace loom::schedule
