// Unit tests for the P3 Task state machine and Brain orchestration flow.

#include "loom/brain/brain.h"
#include "loom/interaction/operation.h"
#include "loom/platform/event_store.h"
#include "loom/platform/question_store.h"
#include "loom/task/task.h"
#include "loom/task/task_store.h"

#include <cstdio>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

namespace {

int test_state_machine() {
  using loom::task::TaskState;
  bool ok = true;
  ok = ok && loom::task::is_valid_transition(TaskState::Draft,
                                               TaskState::Validating);
  ok = ok && loom::task::is_valid_transition(TaskState::Running,
                                               TaskState::RecoveryRequired);
  ok = ok && !loom::task::is_valid_transition(TaskState::Completed,
                                                TaskState::Draft);
  ok = ok && !loom::task::is_valid_transition(TaskState::Blocked,
                                                TaskState::Blocked);
  std::printf("test_state_machine: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_brain_flow() {
  const std::string dir = "/tmp/loom-p3-test";
  ::mkdir(dir.c_str(), 0755);

  loom::platform::EventStore events;
  loom::platform::QuestionStore questions;
  loom::task::TaskStore tasks;
  events.open(dir + "/events.db");
  questions.open(dir + "/questions.db");
  tasks.open(dir + "/tasks.db");

  tasks.set_event_sink([&events](const std::string& type,
                                  const std::string& payload) {
    loom::platform::EventEnvelope envelope;
    envelope.event_id = "e-" + type + "-" + payload;
    envelope.event_type = type;
    envelope.occurred_at_ms = 0;
    envelope.observed_at_ms = 0;
    envelope.source_id = "loom-brain";
    envelope.payload = payload;
    envelope.severity = loom::platform::Severity::Info;
    events.add_event(envelope);
  });

  loom::interaction::OperationEngine engine;
  loom::interaction::OperationHandler open_handler;
  open_handler.operation_type = "open";
  open_handler.action = [](const loom::interaction::Operation& op) {
    return loom::interaction::OperationResult::accepted(op, "proposal prepared");
  };
  engine.register_operation(open_handler);
  loom::interaction::OperationHandler search_handler;
  search_handler.operation_type = "search";
  search_handler.action = [](const loom::interaction::Operation& op) {
    return loom::interaction::OperationResult::accepted(op, "proposal prepared");
  };
  engine.register_operation(search_handler);

  loom::brain::StateCollector collector;
  loom::brain::Brain brain(&events, &questions, &tasks, nullptr, &engine,
                           &collector);

  bool ok = true;

  // 1) Known command -> task proposal (Brain proposes; it does not execute).
  const auto r1 = brain.submit_request("open task t1");
  bool found_task = false;
  for (const auto& t : tasks.load_all()) {
    if (t.task_id == r1.task_id && t.state == loom::task::TaskState::Draft) {
      found_task = true;
    }
  }
  ok = ok && r1.status == "proposed" && !r1.task_id.empty() && found_task;
  std::printf("test_brain_flow: known->proposed %s\n", ok ? "PASS" : "FAIL");

  // 2) Unknown verb -> durable user question.
  const auto r2 = brain.submit_request("help me with foo bar");
  std::vector<loom::platform::UserQuestion> pending;
  questions.load_by_status("pending", pending);
  ok = ok && r2.status == "asked" && !r2.question_id.empty() && pending.size() == 1;
  std::printf("test_brain_flow: unknown->question %s\n", ok ? "PASS" : "FAIL");

  // 3) Answer -> flow continues (task proposal from answer text).
  ok = ok && brain.answer_question(r2.question_id, "open task t2");
  bool task2 = false;
  for (const auto& t : tasks.load_all()) {
    if (t.description == "open task t2") {
      task2 = true;
    }
  }
  ok = ok && task2;
  std::printf("test_brain_flow: answer->continue %s\n", ok ? "PASS" : "FAIL");

  // 4) Consult with disabled gateway returns empty and never executes.
  ok = ok && brain.consult("check state").empty();
  std::printf("test_brain_flow: consult-disabled %s\n", ok ? "PASS" : "FAIL");

  // 5) Patrol inspects tasks.
  const auto patrol = brain.patrol();
  ok = ok && patrol.inspected_tasks >= 2;
  std::printf("test_brain_flow: patrol %s\n", ok ? "PASS" : "FAIL");

  // 6) Restart recovery from persisted stores.
  tasks.close();
  events.close();
  questions.close();
  events.open(dir + "/events.db");
  questions.open(dir + "/questions.db");
  tasks.open(dir + "/tasks.db");
  const auto report = brain.recover();
  ok = ok && report.active_tasks >= 2;
  std::printf("test_brain_flow: restart-recovery %s\n", ok ? "PASS" : "FAIL");

  std::printf("test_brain_flow: overall %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

}  // namespace

int main() {
  int rc = 0;
  rc |= test_state_machine();
  rc |= test_brain_flow();
  return rc;
}