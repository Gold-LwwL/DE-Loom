#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "loom/brain/decision_engine.h"
#include "loom/brain/patrol.h"
#include "loom/brain/state_collector.h"

#include "loom/interaction/command_parser.h"
#include "loom/interaction/operation.h"

#include "loom/platform/event_store.h"
#include "loom/platform/model_gateway.h"
#include "loom/platform/question_store.h"
#include "loom/task/task_store.h"

namespace loom::brain {

// Result of a user request submission.
struct SubmitResult {
  std::string status;  // proposed | asked | denied | parse_error
  std::string task_id;
  std::string question_id;
  std::string detail;
};

// Minimal Loom Brain (docs/03 first version + docs/14 boundary): receives user
// requests, decides rule-first (or model consultation), creates task proposals
// and durable user questions, tracks state, patrols, and recovers after restart.
// The Brain never executes business commands directly.
class Brain {
 public:
  Brain();
  Brain(platform::EventStore* events, platform::QuestionStore* questions,
        task::TaskStore* tasks, platform::ModelGateway* gateway,
        interaction::OperationEngine* engine, StateCollector* collector);
  ~Brain();

  // Starts/stops the required periodic patrol loop. The loop is event-driven
  // between ticks and never executes business commands itself.
  void start_patrol(int interval_ms = 60000);
  void stop_patrol();

  // Submits a user request: parse -> Operation Engine validation -> rule
  // decision -> task proposal (Draft) or durable user question.
  SubmitResult submit_request(const std::string& text,
                              const std::string& correlation_id = "",
                              const std::string& causation_id = "");

  // Records an answer; continues flow by re-parsing the answer as a
  // business request to create a task proposal.
  bool answer_question(const std::string& question_id, const std::string& answer,
                       const std::string& correlation_id = "",
                       const std::string& causation_id = "");

  // Model consultation (suggestion only; never executes commands).
  // Returns the model response body, or "" when unavailable/disabled.
  std::string consult(const std::string& query);

  bool model_enabled() const;
  std::string model_status() const;

  PatrolResult patrol();

  // Current state observed by the session StateCollector. The snapshot is a
  // point-in-time view; callers must not treat it as historical fact.
  StateCollector::Snapshot state_snapshot() const;

  // Recovery report after loading persisted state (restart reconciliation).
  struct RecoveryReport {
    int active_tasks = 0;
    int recovery_required = 0;
    int pending_questions = 0;
    int expired_questions = 0;
    std::vector<std::string> notes;
  };
  RecoveryReport recover();

 private:
  std::string persist(const std::string& event_type, const std::string& payload,
                      const std::string& correlation_id = "",
                      const std::string& causation_id = "");

  platform::EventStore* events_ = nullptr;
  platform::QuestionStore* questions_ = nullptr;
  task::TaskStore* tasks_ = nullptr;
  platform::ModelGateway* gateway_ = nullptr;
  interaction::OperationEngine* engine_ = nullptr;
  StateCollector* collector_ = nullptr;
  DecisionEngine decision_;
  Patrol patrol_;
  std::atomic<uint64_t> event_sequence_{0};
  std::atomic<bool> patrol_running_{false};
  std::thread patrol_thread_;
  std::mutex patrol_mutex_;
  std::condition_variable patrol_cv_;
};

}  // namespace loom::brain
