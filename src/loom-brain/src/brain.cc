#include "loom/brain/brain.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <map>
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

std::string json_escape(const std::string& input) {
  std::string out;
  out.reserve(input.size() + 8);
  for (unsigned char c : input) {
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

int64_t wall_clock_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::string lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char c) {
                   return static_cast<char>(std::tolower(c));
                 });
  return value;
}

bool contains(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

bool contains_token(const std::string& text, const std::string& token) {
  std::size_t pos = text.find(token);
  while (pos != std::string::npos) {
    const bool left_ok = pos == 0 || !std::isalnum(
        static_cast<unsigned char>(text[pos - 1]));
    const std::size_t end = pos + token.size();
    const bool right_ok = end == text.size() || !std::isalnum(
        static_cast<unsigned char>(text[end]));
    if (left_ok && right_ok) return true;
    pos = text.find(token, pos + 1);
  }
  return false;
}

struct RequestIntent {
  std::string execution;
  std::string identity;
  std::string action = "launch";
  std::string application_id;
  std::string command;
  std::string args;
  std::string path;
  std::vector<std::string> targets;
  bool confident = false;
  std::string reason;
};

RequestIntent classify_request(
    const std::string& text,
    const interaction::CommandParseResult& parsed) {
  RequestIntent intent;
  const std::string normalized = lower(text);
  const std::vector<std::pair<std::string, std::string>> apps = {
      {"终端", "xterm"}, {"xterm", "xterm"}, {"terminal", "xterm"},
      {"浏览器", "firefox"}, {"firefox", "firefox"}, {"网页", "firefox"},
      {"vim", "vim"}, {"gvim", "vim"}, {"emacs", "emacs"},
      {"nano", "nano"}, {"htop", "htop"}, {"top", "top"},
      {"bash", "bash"}, {"sh", "sh"}, {"gimp", "gimp"},
  };
  for (const auto& [alias, app] : apps) {
    const bool matched = alias.find_first_not_of("abcdefghijklmnopqrstuvwxyz") ==
                                 std::string::npos
                             ? contains_token(normalized, alias)
                             : contains(normalized, alias);
    if (matched) {
      intent.application_id = app;
      break;
    }
  }

  const bool close_request = contains(normalized, "关闭") ||
                             contains(normalized, "退出") ||
                             contains_token(normalized, "close") ||
                             contains_token(normalized, "quit");
  const bool launch_request = contains(normalized, "打开") ||
                              contains(normalized, "启动") ||
                              contains(normalized, "运行") ||
                              contains_token(normalized, "open") ||
                              contains_token(normalized, "launch") ||
                              contains_token(normalized, "start") ||
                              contains_token(normalized, "run");
  const bool document_request = contains(normalized, "文件") ||
                                contains(normalized, "文档") ||
                                contains(normalized, "读取") ||
                                contains(normalized, "编辑") ||
                                contains(normalized, "保存") ||
                                contains_token(normalized, "file") ||
                                contains_token(normalized, "document") ||
                                contains_token(normalized, "read") ||
                                contains_token(normalized, "edit") ||
                                contains_token(normalized, "save");
  const bool command_request = contains(normalized, "检查") ||
                               contains(normalized, "查看") ||
                               contains(normalized, "执行") ||
                               contains(normalized, "磁盘") ||
                               contains(normalized, "内存") ||
                               contains(normalized, "系统") ||
                               contains(normalized, "命令") ||
                               contains(normalized, "当前目录") ||
                               contains(normalized, "文件列表");

  if (close_request && !intent.application_id.empty()) {
    intent.execution = "application_action";
    intent.identity = "app.close";
    intent.action = "close";
    intent.confident = true;
    intent.reason = "rule-first: close application request";
    return intent;
  }
  if (document_request) {
    intent.execution = "document_operation";
    intent.identity = "document.read";
    intent.action = contains(normalized, "保存") || contains_token(normalized, "save")
                        ? "save"
                        : "read";
    intent.path = parsed.operation.targets.empty()
                      ? std::string()
                      : parsed.operation.targets.front();
    intent.confident = true;
    intent.reason = "rule-first: document request";
    return intent;
  }
  if (command_request) {
    intent.execution = "command_execution";
    intent.identity = "system.command";
    if (contains(normalized, "磁盘") || contains(normalized, "df")) {
      intent.command = "df";
      intent.args = "-h";
    } else if (contains(normalized, "内存") || contains(normalized, "free")) {
      intent.command = "free";
      intent.args = "-h";
    } else if (contains(normalized, "系统") || contains(normalized, "uname")) {
      intent.command = "uname";
      intent.args = "-a";
    } else if (contains(normalized, "当前目录") || contains(normalized, "pwd")) {
      intent.command = "pwd";
    } else if (contains(normalized, "文件列表") || contains(normalized, "ls")) {
      intent.command = "ls";
      intent.args = "-la";
    } else if (contains(normalized, "磁盘占用") || contains(normalized, "du")) {
      intent.command = "du";
      intent.args = "-h --max-depth=1";
    } else if (contains(normalized, "日期") || contains(normalized, "date")) {
      intent.command = "date";
      intent.args = "+%Y-%m-%d";
    } else {
      intent.command = parsed.operation.type;
    }
    intent.confident = !intent.command.empty();
    intent.reason = "rule-first: allowed system command request";
    return intent;
  }
  if (launch_request && !intent.application_id.empty()) {
    intent.execution = "application_action";
    intent.identity = "app.launch";
    intent.action = "launch";
    intent.confident = true;
    intent.reason = "rule-first: launch application request";
    return intent;
  }
  const bool object_request = contains(normalized, "查找") ||
                              contains(normalized, "搜索") ||
                              contains(normalized, "定位") ||
                              contains_token(normalized, "find") ||
                              contains_token(normalized, "search") ||
                              contains_token(normalized, "locate");
  const bool known_verb =
      parsed.operation.type == "open" || parsed.operation.type == "search" ||
      parsed.operation.type == "show" || parsed.operation.type == "load";
  if (object_request || (known_verb && !parsed.operation.targets.empty())) {
    intent.execution = "object_lookup";
    intent.identity = parsed.operation.type.empty() ? "object.lookup"
                                                    : parsed.operation.type;
    intent.targets = parsed.operation.targets;
    intent.confident = true;
    intent.reason = "rule-first: object lookup request";
  }
  return intent;
}

std::string intent_parameters(const RequestIntent& intent,
                              const interaction::CommandParseResult& parsed) {
  std::string parameters = "type=" + intent.identity +
                           ";targets=" + join_targets(intent.targets);
  if (!intent.action.empty()) parameters += ";action=" + intent.action;
  if (!intent.application_id.empty()) {
    parameters += ";app=" + intent.application_id;
  }
  if (!intent.command.empty()) parameters += ";command=" + intent.command;
  if (!intent.args.empty()) parameters += ";args=" + intent.args;
  if (!intent.path.empty()) parameters += ";path=" + intent.path;
  if (!parsed.line.empty()) parameters += ";request=" + parsed.line;
  return parameters;
}

}  // namespace

Brain::Brain(platform::EventStore* events, platform::QuestionStore* questions,
             task::TaskStore* tasks, platform::ModelGateway* gateway,
             interaction::OperationEngine* engine, StateCollector* collector)
    : events_(events), questions_(questions), tasks_(tasks), gateway_(gateway),
      engine_(engine), collector_(collector), patrol_() {}

Brain::Brain() = default;

Brain::~Brain() { stop_patrol(); }

void Brain::start_patrol(int interval_ms) {
  if (interval_ms <= 0) {
    interval_ms = 60000;
  }
  if (patrol_running_.exchange(true)) {
    return;
  }
  patrol_thread_ = std::thread([this, interval_ms]() {
    std::unique_lock<std::mutex> lock(patrol_mutex_);
    while (patrol_running_.load()) {
      patrol_cv_.wait_for(lock, std::chrono::milliseconds(interval_ms),
                          [this]() { return !patrol_running_.load(); });
      if (!patrol_running_.load()) {
        break;
      }
      lock.unlock();
      try {
        patrol();
      } catch (...) {
        // A patrol failure must not kill the supervision loop.
      }
      lock.lock();
    }
  });
}

void Brain::stop_patrol() {
  if (!patrol_running_.exchange(false)) {
    return;
  }
  patrol_cv_.notify_all();
  if (patrol_thread_.joinable()) {
    patrol_thread_.join();
  }
}

std::string Brain::persist(const std::string& event_type,
                           const std::string& payload,
                           const std::string& correlation_id,
                           const std::string& causation_id) {
  if (events_ == nullptr) {
    return std::string();
  }
  loom::platform::EventEnvelope envelope;
  const int64_t now = wall_clock_ms();
  envelope.event_id = "ev-" + event_type + "-" + std::to_string(now) + "-" +
                      std::to_string(event_sequence_.fetch_add(1));
  envelope.event_type = event_type;
  envelope.occurred_at_ms = now;
  envelope.observed_at_ms = now;
  envelope.source_id = "loom-brain";
  envelope.correlation_id = correlation_id;
  envelope.causation_id = causation_id;
  envelope.payload = payload;
  envelope.severity = loom::platform::Severity::Info;
  events_->add_event(envelope);
  return envelope.event_id;
}

SubmitResult Brain::submit_request(const std::string& text,
                                   const std::string& correlation_id,
                                   const std::string& causation_id) {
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

  const std::string request_event_id =
      persist("brain.request.received", "request=" + text, correlation_id,
              causation_id);

  interaction::Operation operation = parsed.operation;
  operation.operation_id = "brain-op-" + std::to_string(wall_clock_ms()) + "-" +
                           std::to_string(event_sequence_.fetch_add(1));
  operation.idempotency_key = operation.operation_id;
  const interaction::OperationResult validation = engine_->validate(operation);
  const bool missing_handler =
      validation.error.find("no handler") != std::string::npos;
  if (!validation.success && !missing_handler) {
    persist("brain.operation.denied",
            "operation=" + operation.type + " error=" + validation.error,
            correlation_id, request_event_id);
    result.status = "denied";
    result.detail = validation.error;
    return result;
  }
  persist(missing_handler ? "brain.operation.unregistered"
                          : "brain.operation.validated",
          "operation=" + operation.type + " targets=" +
              join_targets(operation.targets),
          correlation_id, request_event_id);

  const RequestIntent intent = classify_request(text, parsed);
  if (intent.confident) {
    task::Task task;
    task.task_id = tasks_->next_task_id();
    task.identity = intent.identity;
    task.description = parsed.line;
    task.parameters = intent_parameters(intent, parsed);
    task.execution = intent.execution;
    task.priority = "normal";
    task.state = task::TaskState::Draft;
    const std::string task_created_event_id =
        "task-created-" + tasks_->next_task_id() + "-" +
        std::to_string(event_sequence_.fetch_add(1));
    const std::string id = tasks_->create_task(
        task, "brain", task_created_event_id, correlation_id,
        request_event_id);
    if (id.empty()) {
      result.status = "proposal_failed";
      result.detail = "task creation failed";
      return result;
    }
    persist("brain.task.proposed",
            "task_id=" + id + " identity=" + task.identity +
                " execution=" + task.execution,
            correlation_id, task_created_event_id);
    result.status = "proposed";
    result.task_id = id;
    result.detail = intent.reason;
    if (gateway_ != nullptr && gateway_->enabled()) {
      const std::string response = consult(decision_.consult_query(parsed));
      persist("model.gateway.suggestion",
              "query=" + decision_.consult_query(parsed) +
                  " response=" + response,
              correlation_id, request_event_id);
    }
    return result;
  }

  const auto decision = decision_.decide(parsed, text);

  if (decision.kind == DecisionKind::ProposeTask) {
    task::Task task;
    task.task_id = tasks_->next_task_id();
    task.identity = parsed.operation.type;
    task.description = parsed.line;
    task.parameters = "type=" + parsed.operation.type + ";targets=" +
                      join_targets(parsed.operation.targets);
    task.execution = "object_lookup";
    task.priority = "normal";
    task.state = task::TaskState::Draft;
    const std::string task_created_event_id =
        "task-created-" + tasks_->next_task_id() + "-" +
        std::to_string(event_sequence_.fetch_add(1));
    const std::string id = tasks_->create_task(
        task, "brain", task_created_event_id, correlation_id,
        request_event_id);
    if (id.empty()) {
      result.status = "proposal_failed";
      result.detail = "task creation failed";
      return result;
    }
    collector_->snapshot();  // keep collector state fresh
    persist("brain.task.proposed",
            "task_id=" + id + " identity=" + task.identity, correlation_id,
            task_created_event_id);
    result.status = "proposed";
    result.task_id = id;
    result.detail = decision.reason;

    // Model consultation as advisory suggestion only (never authorization).
    if (gateway_ != nullptr && gateway_->enabled()) {
      const std::string query = decision_.consult_query(parsed);
      const std::string response = consult(query);
      persist("model.gateway.suggestion",
              "query=" + query + " response=" + response, correlation_id,
              request_event_id);
    }
    return result;
  }

  // Ask user: create durable question; model suggestion advisory only.
  if (gateway_ != nullptr && gateway_->enabled()) {
    const std::string query = decision_.consult_query(parsed);
    const std::string response = consult(query);
    persist("model.gateway.suggestion",
            "query=" + query + " response=" + response, correlation_id,
            request_event_id);
  }

  platform::UserQuestion question = decision.question;
  question.context_id = parsed.operation.context_id;
  question.answered_at_ms = 0;
  if (questions_ == nullptr || !questions_->add_question(question)) {
    result.status = "question_failed";
    result.detail = "question creation failed";
    return result;
  }
  const std::string question_event_id = persist(
      "user.question.created",
      "question_id=" + question.question_id + " context=" +
          question.context_id,
      correlation_id, request_event_id);
  result.status = "asked";
  result.question_id = question.question_id;
  result.detail = decision.reason;
  (void)question_event_id;
  return result;
}

bool Brain::answer_question(const std::string& question_id,
                            const std::string& answer,
                            const std::string& correlation_id,
                            const std::string& causation_id) {
  if (questions_ == nullptr || !questions_->answer(question_id, answer)) {
    return false;
  }
  const std::string answer_event_id = persist(
      "user.question.answered",
      "question_id=" + question_id + " answer=" + answer, correlation_id,
      causation_id);

  // Continue flow: re-parse the answer as a business request to create a
  // task proposal.
  const interaction::CommandParseResult parsed = interaction::CommandParser().parse(answer);
  const RequestIntent intent = classify_request(answer, parsed);
  if (parsed.ok && engine_ != nullptr && tasks_ != nullptr &&
      (intent.confident || !parsed.operation.targets.empty())) {
    task::Task task;
    task.task_id = tasks_->next_task_id();
    task.identity = intent.confident ? intent.identity : parsed.operation.type;
    task.description = answer;
    task.parameters = intent.confident
                          ? intent_parameters(intent, parsed)
                          : "type=" + parsed.operation.type + ";targets=" +
                                join_targets(parsed.operation.targets);
    task.execution = intent.confident ? intent.execution : "object_lookup";
    task.priority = "normal";
    task.state = task::TaskState::Draft;
    const std::string task_created_event_id =
        "task-created-" + tasks_->next_task_id() + "-" +
        std::to_string(event_sequence_.fetch_add(1));
    const std::string id = tasks_->create_task(
        task, "brain-after-answer", task_created_event_id, correlation_id,
        answer_event_id);
    if (!id.empty()) {
      persist("brain.task.proposed",
              "task_id=" + id + " identity=" + task.identity +
                  " execution=" + task.execution,
              correlation_id, task_created_event_id);
      return true;
    }
  }
  return false;
}

bool Brain::model_enabled() const {
  return gateway_ != nullptr && gateway_->enabled();
}

std::string Brain::model_status() const {
  return model_enabled() ? "enabled" : "disabled";
}

std::string Brain::consult(const std::string& query) {
  if (gateway_ == nullptr || !gateway_->enabled()) {
    persist("model.gateway.skipped", "query=" + query);
    return {};
  }
  const std::string body =
      "{\"purpose\":\"brain-consult\",\"question\":\"" +
      json_escape(query) + "\"}";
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

StateCollector::Snapshot Brain::state_snapshot() const {
  return collector_ != nullptr ? collector_->snapshot()
                               : StateCollector::Snapshot{};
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
  report.pending_questions = static_cast<int>(pending.size());
  std::vector<platform::UserQuestion> expired;
  questions_->load_by_status("expired", expired);
  report.expired_questions = static_cast<int>(expired.size());
  // Checkpoint reconciliation: each transition leaves a durable checkpoint;
  // report how many active tasks have checkpoints so recovery can resume from
  // them (docs/12 data recovery).
  int checkpoint_tasks = 0;
  for (const auto& task : tasks_all) {
    if (tasks_->load_checkpoints(task.task_id).size() > 0) {
      ++checkpoint_tasks;
    }
  }
  report.notes.push_back("checkpoints=" + std::to_string(checkpoint_tasks));
  return report;
}

}  // namespace loom::brain
