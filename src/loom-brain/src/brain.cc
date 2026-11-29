#include "loom/brain/brain.h"

#include <chrono>
#include <sstream>

#include "loom/interaction/command_parser.h"

namespace loom::brain {

namespace {

std::string join_targets(const std::vector<std::string>& targets) {
  std::string out;
  for (const auto& t : targets) {
    if (!out.empty()) {
      out += ";";
    }
    out += t;
  }
  return out;
}

}  // namespace

Brain::Brain(platform::EventStore* events, platform::QuestionStore* questions,
             task::TaskStore* tasks, platform::ModelGateway* gateway,
             interaction::OperationEngine* engine, StateCollector* collector)
    : events_(events), questions_(questions), tasks_(tasks), gateway_(gateway),
      engine_(engine), collector_(collector), patrol_() {}

Brain::Brain() = default;

void Brain::persist(const std::string& event_type, const std::string& payload) {
  if (events_ != nullptr) {
    loom::platform::EventEnvelope envelope;
    envelope.event_id = "ev-" + event_type + "-" + std::to_string(payload.size());
    envelope.event_type = event_type;
    envelope.occurred_at_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count();
    envelope.observed_at_ms = envelope.occurred_at_ms;
    envelope.source_id = "loom-brain";
    envelope.payload = payload;
    envelope.severity = loom::platform::Severity::Info;
    events_->add_event(envelope);
  }
}

SubmitResult Brain::submit_request(const std::string& text) {
  SubmitResult result;
  if (events_ == nullptr || tasks_ == nullptr || questions_ == nullptr ||
      engine_ == nullptr || collector_ == nullptr) {
    result.status = "incomplete";
    result.detail = "brain dependencies not initialized";
    return result;
  }

  const interaction::CommandParseResult parsed = interaction::CommandParser().parse(text);
  if (!parsed.ok) {
    result.status = "parse_error";
    result.detail = parsed.error;
    return result;
  }

  // Only known operation types go through the engine; unknown types fall to
  // the decision step so the user can be asked to clarify.
  if (engine_->has_handler(parsed.operation.type)) {
    const auto engine_result = engine_->execute(parsed.operation);
    if (!engine_result.success) {
      result.status = "denied";
      result.detail = engine_result.error;
      return result;
    }
  }

  const auto decision = decision_.decide(parsed, text);

  if (decision.kind == DecisionKind::ProposeTask) {
    task::Task task;
    task.task_id = tasks_->next_task_id();
    task.identity = parsed.operation.type;
    task.description = parsed.line;
    task.parameters = "type=" + parsed.operation.type + ";targets=" +
                      join_targets(parsed.operation.targets);
    task.priority = "normal";
    task.state = task::TaskState::Draft;
    const std::string id = tasks_->create_task(task, "brain");
    if (id.empty()) {
      result.status = "proposal_failed";
      result.detail = "task creation failed";
      return result;
    }
    collector_->snapshot();  // keep collector state fresh
    persist("task.proposed", "task_id=" + id + " identity=" + task.identity);
    result.status = "proposed";
    result.task_id = id;
    result.detail = decision.reason;

    // Model consultation as advisory suggestion only (never authorization).
    if (gateway_ != nullptr && gateway_->enabled()) {
      const std::string query = decision_.consult_query(parsed);
      const std::string response = consult(query);
      persist("model.gateway.suggestion",
              "query=" + query + " response=" + response);
    }
    return result;
  }

  // Ask user: create durable question; model suggestion advisory only.
  if (gateway_ != nullptr && gateway_->enabled()) {
    const std::string query = decision_.consult_query(parsed);
    const std::string response = consult(query);
    persist("model.gateway.suggestion",
            "query=" + query + " response=" + response);
  }

  platform::UserQuestion question = decision.question;
  question.context_id = parsed.operation.context_id;
  question.answered_at_ms = 0;
  if (questions_ == nullptr || !questions_->add_question(question)) {
    result.status = "question_failed";
    result.detail = "question creation failed";
    return result;
  }
  persist("user.question.created",
          "question_id=" + question.question_id + " context=" +
              question.context_id);
  result.status = "asked";
  result.question_id = question.question_id;
  result.detail = decision.reason;
  return result;
}

bool Brain::answer_question(const std::string& question_id,
                            const std::string& answer) {
  if (questions_ == nullptr || !questions_->answer(question_id, answer)) {
    return false;
  }
  persist("user.question.answered",
          "question_id=" + question_id + " answer=" + answer);

  // Continue flow: re-parse the answer as a business request to create a
  // task proposal.
  const interaction::CommandParseResult parsed = interaction::CommandParser().parse(answer);
  if (parsed.ok && engine_ != nullptr && !parsed.operation.targets.empty()) {
    task::Task task;
    task.task_id = tasks_->next_task_id();
    task.identity = parsed.operation.type;
    task.description = answer;
    task.parameters = "type=" + parsed.operation.type + ";targets=" +
                      join_targets(parsed.operation.targets);
    task.priority = "normal";
    task.state = task::TaskState::Draft;
    const std::string id = tasks_->create_task(task, "brain-after-answer");
    if (!id.empty()) {
      persist("task.proposed", "task_id=" + id + " identity=" + task.identity);
      return true;
    }
  }
  return true;
}

std::string Brain::consult(const std::string& query) {
  if (gateway_ == nullptr || !gateway_->enabled()) {
    persist("model.gateway.skipped", "query=" + query);
    return {};
  }
  const std::string body =
      "{\"purpose\":\"brain-consult\",\"question\":\"" + query + "\"}";
  const std::string response = gateway_->post_json("/api/generate", body);
  if (!response.empty()) {
    persist("model.gateway.response", "query=" + query + " response=" + response);
  }
  return response;
}

PatrolResult Brain::patrol() {
  if (tasks_ == nullptr || questions_ == nullptr) {
    return PatrolResult{};
  }
  PatrolResult result = patrol_.inspect(*tasks_, *questions_);
  persist("patrol.completed",
          "stale=" + std::to_string(result.stale_tasks) +
              " expired=" + std::to_string(result.expired_questions) +
              " notes=" + std::to_string(result.notes.size()));
  return result;
}

Brain::RecoveryReport Brain::recover() {
  RecoveryReport report;
  if (tasks_ == nullptr || questions_ == nullptr) {
    report.notes.push_back("dependencies not initialized");
    return report;
  }
  const std::vector<task::Task> tasks_all = tasks_->load_all();
  report.active_tasks = 0;
  report.recovery_required = 0;

  for (const auto& task : tasks_all) {
    const task::TaskState original = task.state;
    if (original == task::TaskState::Running ||
        original == task::TaskState::Paused ||
        original == task::TaskState::Queued) {
      // Unverified running tasks need reconciliation (docs/12 recovery).
      const std::string id = task.task_id;
      if (tasks_->transition_task(id, original, task::TaskState::RecoveryRequired,
                                  "restart reconciliation", "brain")) {
        report.recovery_required++;
        report.notes.push_back(id + " recovery_required");
      }
    } else if (original != task::TaskState::Completed &&
               original != task::TaskState::Cancelled) {
      report.active_tasks++;
    }
  }

  std::vector<platform::UserQuestion> pending;
  questions_->load_by_status("pending", pending);
  const int pending_count = static_cast<int>(pending.size());
  report.pending_questions = pending_count;
  report.expired_questions = 0;
  return report;
}

}  // namespace loom::brain
