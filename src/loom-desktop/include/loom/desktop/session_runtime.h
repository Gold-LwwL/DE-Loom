#pragma once

#include <memory>
#include <string>

#include "loom/brain/brain.h"
#include "loom/interaction/operation.h"
#include "loom/object/object_store.h"
#include "loom/platform/event_store.h"
#include "loom/platform/question_store.h"
#include "loom/runtime/runtime.h"
#include "loom/schedule/scheduler.h"
#include "loom/task/task_store.h"

namespace loom::desktop {

// Unified session assembly. Owns the persistent stores and domain services,
// and uses ApplicationRuntime for module lifecycle, health and close order.
class SessionRuntime {
 public:
  SessionRuntime();
  ~SessionRuntime();

  SessionRuntime(const SessionRuntime&) = delete;
  SessionRuntime& operator=(const SessionRuntime&) = delete;

  bool start(const std::string& state_dir, std::string* error = nullptr);
  void stop();
  bool started() const { return started_; }
  const std::string& last_error() const { return last_error_; }

  loom::platform::EventStore* events() const;
  loom::platform::QuestionStore* questions() const;
  loom::object::ObjectStore* objects() const;
  loom::task::TaskStore* tasks() const;
  loom::interaction::OperationEngine* operations() const;
  loom::brain::Brain* brain() const;
  loom::schedule::Scheduler* scheduler() const;
  loom::brain::StateCollector* collector() const;
  loom::runtime::ApplicationRuntime& runtime();
  loom::runtime::RuntimeStateSnapshot state() const;
  loom::runtime::RuntimeHealth health() const;
  std::string model_status() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  bool started_ = false;
  std::string last_error_;
};

}  // namespace loom::desktop
