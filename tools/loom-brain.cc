// P3: Loom Brain CLI entry (docs/03 first version scope).
//
// Commands:
//   request <text>       -> submit user request (propose task or question)
//   answer <qid> <text>  -> record answer, continue flow (re-parse answer)
//   consult <query>      -> model consultation (suggestion only)
//   patrol                -> periodic patrol (stale tasks / expired questions)
//   recover               -> restart recovery report
//   status                -> show tasks and pending questions
//   quit
//
// Environment: LOOM_MODEL_URL enables model consultation; otherwise skipped.

#include "loom/brain/brain.h"
#include "loom/interaction/command_parser.h"
#include "loom/interaction/operation.h"
#include "loom/task/task_store.h"

#include <cstdio>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>
#include <functional>

namespace {

std::string g_dir = "/tmp/loom-p3";

void ensure_dir() {
  if (::access(g_dir.c_str(), X_OK) != 0) {
    ::mkdir(g_dir.c_str(), 0755);
  }
}

struct Dependencies {
  loom::platform::EventStore events;
  loom::platform::QuestionStore questions;
  loom::task::TaskStore tasks;
  loom::platform::ModelGateway gateway;
};

Dependencies* make_dependencies() {
  auto* deps = new Dependencies();
  ensure_dir();
  deps->events.open(g_dir + "/loom-events.db");
  deps->questions.open(g_dir + "/loom-questions.db");
  deps->tasks.open(g_dir + "/loom-tasks.db");
  deps->tasks.set_event_sink(
      [deps](const std::string& type, const std::string& payload) {
        loom::platform::EventEnvelope envelope;
        envelope.event_id = "evt-" + type + "-" + payload;
        envelope.event_type = type;
        envelope.occurred_at_ms = 0;
        envelope.observed_at_ms = 0;
        envelope.source_id = "loom-brain";
        envelope.payload = payload;
        envelope.severity = loom::platform::Severity::Info;
        deps->events.add_event(envelope);
      });
  const char* model_url = std::getenv("LOOM_MODEL_URL");
  if (model_url != nullptr && model_url[0] != '\0') {
    deps->gateway.configure(model_url);
  }
  return deps;
}

std::string join(const std::vector<std::string>& items);

void register_engine_handlers(loom::interaction::OperationEngine& engine) {
  auto add_handler = [&engine](const std::string& type) {
    loom::interaction::OperationHandler handler;
    handler.operation_type = type;
    handler.action = [](const loom::interaction::Operation& op) ->
                      loom::interaction::OperationResult {
      if (op.type == "open") {
        return loom::interaction::OperationResult::accepted(
            op, "proposal prepared: open");
      }
      if (op.type == "search") {
        return loom::interaction::OperationResult::accepted(
            op, "proposal prepared: search targets=" + join(op.targets));
      }
      if (op.type == "show") {
        return loom::interaction::OperationResult::accepted(
            op, "proposal prepared: show");
      }
      if (op.type == "load") {
        return loom::interaction::OperationResult::accepted(
            op, "proposal prepared: load");
      }
      return loom::interaction::OperationResult::denied("no handler");
    };
    engine.register_operation(handler);
  };
  add_handler("open");
  add_handler("search");
  add_handler("show");
  add_handler("load");
}

std::string join(const std::vector<std::string>& items) {
  std::string out;
  for (const auto& it : items) {
    if (!out.empty()) out += ";";
    out += it;
  }
  return out;
}

// Engine and collector outlive the Brain (main scope), so the Brain's raw
// pointers stay valid for its whole lifetime.
void make_brain(Dependencies& deps, loom::interaction::OperationEngine& engine,
                loom::brain::StateCollector& collector,
                loom::brain::Brain& out_brain) {
  register_engine_handlers(engine);
  out_brain = loom::brain::Brain(&deps.events, &deps.questions, &deps.tasks,
                                 &deps.gateway, &engine, &collector);
}

}  // namespace

int main(int argc, char** argv) {
  ensure_dir();
  const char* display = std::getenv("DISPLAY");
  if (display == nullptr || display[0] == '\0') {
    std::fprintf(stderr, "loom-brain: DISPLAY not set\n");
    return 2;
  }

  auto deps = make_dependencies();
  loom::interaction::OperationEngine engine;
  loom::brain::StateCollector collector;
  loom::brain::Brain brain;
  make_brain(*deps, engine, collector, brain);

  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) {
    args.push_back(argv[i]);
  }
  const std::string cmd = args.empty() ? "status" : args[0];
  if (cmd == "request" && args.size() >= 2) {
    const auto result = brain.submit_request(args[1]);
    std::printf("request: status=%s task_id=%s question_id=%s detail=%s\n",
                result.status.c_str(), result.task_id.c_str(),
                result.question_id.c_str(), result.detail.c_str());
  } else if (cmd == "answer" && args.size() >= 3) {
    const bool ok = brain.answer_question(args[1], args[2]);
    std::printf("answer: %s\n", ok ? "OK" : "FAILED");
  } else if (cmd == "consult" && args.size() >= 2) {
    const std::string resp = brain.consult(args[1]);
    if (resp.empty()) {
      std::printf("consult: skipped/unavailable (model not configured or unreachable)\n");
    } else {
      std::printf("consult: %s\n", resp.c_str());
    }
  } else if (cmd == "patrol") {
    const auto patrol = brain.patrol();
    std::printf("patrol: inspected=%d stale=%d expired=%d notes=%zu\n",
                patrol.inspected_tasks, patrol.stale_tasks,
                patrol.expired_questions, patrol.notes.size());
  } else if (cmd == "recover") {
    const auto report = brain.recover();
    std::printf("recover: active_tasks=%d recovery_required=%d pending_questions=%d\n",
                report.active_tasks, report.recovery_required,
                report.pending_questions);
  } else if (cmd == "status") {
    for (const auto& task : deps->tasks.load_all()) {
      std::printf("task %s state=%s progress=%d desc=%s\n", task.task_id.c_str(),
                  loom::task::to_string(task.state), task.progress,
                  task.description.c_str());
    }
    std::vector<loom::platform::UserQuestion> pending;
    deps->questions.load_by_status("pending", pending);
    std::printf("pending questions: %zu\n", pending.size());
  } else if (cmd == "quit") {
    return 0;
  } else {
    std::printf("unknown command %s\n", cmd.c_str());
  }
  return 0;
}
