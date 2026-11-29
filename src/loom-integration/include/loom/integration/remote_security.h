#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace loom::integration {

// Remote operation authorization result.
enum class AuthDecision : uint8_t {
  Allow,
  Deny,
  NeedsConfirmation,
};

// A permission rule for remote operations (docs/10 §4).
struct PermissionRule {
  std::string operation;   // e.g. "file.read", "process.exec"
  std::string subject;     // scope: path prefix, host, command name
  AuthDecision decision = AuthDecision::Deny;
  bool require_audit = true;
};

// Audit record for every remote operation.
struct AuditRecord {
  std::string operation;
  std::string subject;
  std::string actor;
  std::string decision;
  int64_t occurred_at_ms = 0;
};

// Remote security model: authentication state, authorization rules, audit
// log, and cancellation.
class RemoteSecurity {
 public:
  void set_authenticated(bool authenticated) { authenticated_ = authenticated; }
  bool authenticated() const { return authenticated_; }

  void add_rule(const PermissionRule& rule) { rules_.push_back(rule); }

  // Evaluates an operation against the rules. The most specific matching
  // rule wins; unmatched operations are denied.
  AuthDecision authorize(const std::string& operation,
                         const std::string& subject) const;

  void record(const AuditRecord& record) { audit_.push_back(record); }
  const std::vector<AuditRecord>& audit_log() const { return audit_; }

  // Cancellation: a cancelled scope rejects all further operations.
  void cancel(const std::string& subject) { cancelled_.push_back(subject); }
  bool is_cancelled(const std::string& subject) const;

 private:
  bool authenticated_ = false;
  std::vector<PermissionRule> rules_;
  std::vector<AuditRecord> audit_;
  std::vector<std::string> cancelled_;
};

}  // namespace loom::integration