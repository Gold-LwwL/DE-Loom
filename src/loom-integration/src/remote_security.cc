#include "loom/integration/remote_security.h"

#include <algorithm>
#include <string>
#include <vector>

namespace loom::integration {

namespace {

bool subject_matches(const std::string& rule_subject, const std::string& subject) {
  if (rule_subject.empty()) {
    return false;
  }
  if (rule_subject == "*") {
    return true;
  }
  return subject.rfind(rule_subject, 0) == 0;
}

}  // namespace

AuthDecision RemoteSecurity::authorize(const std::string& operation,
                                       const std::string& subject) const {
  if (!authenticated_) {
    return AuthDecision::Deny;
  }
  if (is_cancelled(subject)) {
    return AuthDecision::Deny;
  }
  AuthDecision decision = AuthDecision::Deny;
  size_t best = 0;
  bool found = false;
  for (const auto& rule : rules_) {
    if (rule.operation != operation) {
      continue;
    }
    if (!subject_matches(rule.subject, subject)) {
      continue;
    }
    // The most specific (longest) matching subject wins.
    if (!found || rule.subject.size() > best) {
      best = rule.subject.size();
      decision = rule.decision;
      found = true;
    }
  }
  return decision;
}

bool RemoteSecurity::is_cancelled(const std::string& subject) const {
  for (const auto& c : cancelled_) {
    if (subject_matches(c, subject)) {
      return true;
    }
  }
  return false;
}

}  // namespace loom::integration
