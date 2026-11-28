// P0.7 validation: minimal Loom Brain prototype.
//
// Per docs/03 first version scope:
//   - receives user requests (console commands),
//   - creates a simple task proposal (controlled event, no execution),
//   - persists events and questions (SQLite),
//   - patrols periodically,
//   - consults a local model HTTP API when configured (opt-in; default off),
//   - never executes shell commands, only creates task proposals.
//
// Console commands:
//   ask <question text>            -> create a durable pending user question
//   answer <question_id> <text>    -> record an answer
//   consult                        -> attempt model consultation if configured
//   patrol                         -> run one patrol tick
//   status                         -> print counts
//   quit                           -> exit cleanly
//
// Environment: LOOM_MODEL_URL=http://127.0.0.1:11434 enables consultation.

#include "loom/platform/event_bus.h"
#include "loom/platform/event_store.h"
#include "loom/platform/model_gateway.h"
#include "loom/platform/question_store.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <chrono>
#include <utility>
#include <vector>

#include <cerrno>
#include <csignal>
#include <sys/stat.h>

namespace {

using loom::platform::EventBus;
using loom::platform::EventEnvelope;
using loom::platform::EventStore;
using loom::platform::ModelGateway;
using loom::platform::QuestionStore;
using loom::platform::UserQuestion;

std::string now_ms() {
  return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count());
}

bool ensure_store_dirs() {
  if (::mkdir("/tmp/loom-p0", 0755) != 0 && errno != EEXIST) {
    std::fprintf(stderr, "brain: cannot create /tmp/loom-p0\n");
    return false;
  }
  return true;
}

bool run_consult(ModelGateway& gateway) {
  const char* url = std::getenv("LOOM_MODEL_URL");
  if (url == nullptr || url[0] == '\0') {
    std::printf("consult skipped: LOOM_MODEL_URL not set (model gateway disabled)\n");
    return false;
  }
  if (!gateway.enabled()) {
    std::printf("consult skipped: model gateway not configured\n");
    return false;
  }
  // Consultation is suggestion data only; never executed as a command.
  std::string body =
      "{\"purpose\":\"p0-validation\",\"question\":\"check desk state\",\"risk\":\"low\"}";
  std::string resp = gateway.post_json("/api/generate", body);
  if (resp.empty()) {
    std::printf("consult failed: model gateway unavailable\n");
    return false;
  }
  std::printf("consult response (suggestion only):\n%s\n", resp);
  return true;
}

void run_patrol(EventBus& bus, QuestionStore& questions, EventStore& events) {
  std::vector<UserQuestion> pending;
  questions.load_by_status("pending", pending);

  EventEnvelope event;
  event.event_id = "patrol-tick";
  event.event_type = "patrol.started";
  event.source_id = "loom-brain";
  event.occurred_at_ms = std::stoll(now_ms().c_str());
  event.observed_at_ms = event.occurred_at_ms;
  event.payload = "patrol tick: pending_questions=" +
                  std::to_string(pending.size());
  events.add_event(event);
  bus.publish(event);
  std::printf("[brain] patrol: pending_questions=%zu\n", pending.size());
}

}  // namespace

int main() {
  if (!ensure_store_dirs()) {
    return 2;
  }

  EventStore events;
  QuestionStore questions;
  if (!events.open("/tmp/loom-p0/loom-events.db")) {
    std::fprintf(stderr, "brain: events store open failed\n");
    return 2;
  }
  if (!questions.open("/tmp/loom-p0/loom-questions.db")) {
    std::fprintf(stderr, "brain: questions store open failed\n");
    return 2;
  }

  EventBus bus;

  // State collector (docs/03): subscribes and prints module/event status.
  bus.subscribe("state_collector", [](const EventEnvelope& e) {
    std::printf("[event] type=%s src=%s payload=%s\n",
                e.event_type.c_str(), e.source_id.c_str(), e.payload.c_str());
  });

  ModelGateway gateway;
  const char* model_url = std::getenv("LOOM_MODEL_URL");
  if (model_url != nullptr && model_url[0] != '\0') {
    gateway.configure(model_url);
  }

  // Console command loop (user requests -> durable state; Brain never runs
  // commands itself, only creates task proposals / records questions).
  bool running = true;
  while (running) {
    std::string line;
    if (!std::getline(std::cin, line)) {
      break;
    }
    std::vector<std::string> parts;
    size_t start = 0;
    while (start < line.size()) {
      size_t sep = line.find(' ', start);
      if (sep == std::string::npos) {
        parts.push_back(line.substr(start));
        break;
      }
      parts.push_back(line.substr(start, sep - start));
      start = sep + 1;
    }
    std::string cmd = parts.empty() ? "" : parts[0];
    if (cmd == "ask") {
      if (parts.size() < 2) {
        std::printf("usage: ask <question text>\n");
        continue;
      }
      UserQuestion q;
      q.question_id = "q-" + std::to_string(std::chrono::steady_clock::now()
                                             .time_since_epoch()
                                             .count());
      q.context_id = "p0";
      q.question = parts[1];
      q.status = "pending";
      q.risk = "low";
      if (questions.add_question(q)) {
        int64_t now = std::stoll(now_ms().c_str());
        EventEnvelope event;
        event.event_id = q.question_id;
        event.event_type = "user.question.created";
        event.occurred_at_ms = now;
        event.observed_at_ms = now;
        event.source_id = "loom-brain";
        event.payload = "question=" + q.question;
        event.severity = loom::platform::Severity::Info;
        bus.publish(event);
        std::printf("[brain] asked user question: %s\n", q.question.c_str());
      } else {
        std::printf("[brain] failed to create question\n");
      }
    } else if (cmd == "answer") {
      if (parts.size() < 3) {
        std::printf("usage: answer <question_id> <text>\n");
        continue;
      }
      if (!questions.answer(parts[1], parts[2])) {
        std::printf("[brain] failed to answer question %s\n", parts[1].c_str());
        continue;
      }
      std::printf("[brain] answered question: %s\n", parts[1].c_str());
    } else if (cmd == "consult") {
      run_consult(gateway);
    } else if (cmd == "patrol") {
      run_patrol(bus, questions, events);
    } else if (cmd == "status") {
      std::vector<UserQuestion> pending;
      int pending_count = questions.load_by_status("pending", pending);
      std::printf("[brain] status: published=%zu pending=%d\n",
                  bus.published_count(), pending_count);
      std::printf("\n");
    } else if (cmd == "quit") {
      running = false;
      break;
    } else {
      std::printf("unknown command %s; try ask/answer/consult/patrol/status/quit\n",
                  cmd.c_str());
    }
  }

  std::printf("[brain] shutdown complete\n");
  return 0;
}
