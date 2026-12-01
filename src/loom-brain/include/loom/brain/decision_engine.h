#pragma once

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

#include "loom/interaction/command_parser.h"
#include "loom/task/task.h"
#include "loom/platform/question_store.h"

namespace loom::brain {

// Decision kinds per docs/03 Decision Engine rule-first path.
enum class DecisionKind { ProposeTask, AskUser, ConsultModel };

struct Decision {
  DecisionKind kind = DecisionKind::AskUser;
  task::Task proposal;
  platform::UserQuestion question;
  std::string consult_query;
  std::string reason;
};

// Rule-first decision engine: deterministic rules first, model consultation
// as an intermediate step, and user questions when undetermined (docs/03 §6).
// The engine never executes commands; it only proposes tasks or questions.
class DecisionEngine {
 public:
  // Rules:
  //   - known business command with targets -> ProposeTask
  //   - unknown verb / empty targets -> AskUser (clarify)
  //   - ambiguous requests can request model consultation before asking user
  Decision decide(const loom::interaction::CommandParseResult& parsed,
                  const std::string& command_text,
                  const std::vector<std::string>& known_verbs = {
                      "open", "search", "show", "load"}) {
    Decision decision;
    const loom::interaction::Operation op = parsed.operation;

    const bool known_verb =
        std::find(known_verbs.begin(), known_verbs.end(), op.type) !=
        known_verbs.end();
    if (parsed.ok && known_verb && !op.targets.empty()) {
      decision.kind = DecisionKind::ProposeTask;
      decision.proposal.task_id = "draft-" + op.operation_id;
      decision.proposal.identity = op.type;
      decision.proposal.description = command_text;
      decision.proposal.state = task::TaskState::Draft;
      decision.reason = "rule-first: business command with targets -> propose task";
      return decision;
    }

    decision.kind = DecisionKind::AskUser;
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    decision.question.question_id = "q-" + std::to_string(now);
    decision.question.created_at_ms = now;
    decision.question.deadline_ms = now + 10 * 60 * 1000;
    decision.question.context_id = op.context_id;
    const std::string target = op.targets.empty()
                                    ? op.type
                                    : op.targets.front();
    decision.question.question =
        "请澄清命令含义或缺失目标: " + op.type + " " + target;
    decision.question.risk = "low";
    decision.question.status = "pending";
    decision.question.default_policy = "ask";
    decision.reason = "rule-first: ambiguous request -> user question required";
    return decision;
  }

  // True if the engine considers the request ambiguous enough to consult the
  // local model (e.g. no clear business verb with targets).
  bool should_consult(const loom::interaction::CommandParseResult& parsed) const {
    const loom::interaction::Operation op = parsed.operation;
    return !parsed.ok ||
           (op.targets.empty() &&
            op.type != "open" && op.type != "search" && op.type != "load");
  }

  std::string consult_query(const loom::interaction::CommandParseResult& parsed) const {
    const loom::interaction::Operation op = parsed.operation;
    return op.type + " " +
           (op.targets.empty() ? op.type : op.targets.front());
  }
};

}  // namespace loom::brain
