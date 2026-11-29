#pragma once

#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace loom::interaction {

// Origin of an operation (docs/06 unified Operation).
enum class OperationOrigin {
  Command,
  Shortcut,
  Mouse,
  DragDrop,
  AiProposal,
};

// Permission scope (docs/14 risk classification).
enum class PermissionScope {
  ReadOnly,
  LocalReversible,
  LocalIrreversible,
  Network,
  System,
  Credential,
};

const char* to_string(OperationOrigin origin);
const char* to_string(PermissionScope scope);

// A unified operation (docs/06 Operation fields).
struct Operation {
  std::string operation_id;
  std::string type;  // verb / action type
  std::vector<std::string> targets;
  std::map<std::string, std::string> params;
  OperationOrigin origin = OperationOrigin::Command;
  std::string context_id;
  std::string requested_by;
  PermissionScope permission_scope = PermissionScope::ReadOnly;
  std::string idempotency_key;
};

// Operation execution result (docs/06 Operation result).
struct OperationResult {
  bool success = false;
  std::string status;  // accepted | produced | denied | cancelled
  std::string error;
  std::string output;

  static OperationResult accepted(const Operation& op, const std::string& output);
  static OperationResult denied(const std::string& reason);
};

// Handler for a single operation type. Business logic is implemented once per
// type and only produces proposals/events; no shell execution.
struct OperationHandler {
  std::string operation_type;
  std::function<OperationResult(const Operation&)> action;
};

// Unified Operation Engine (docs/06): validates idempotency and permission,
// dispatches to the per-type handler. Handlers describe the business action
// (proposal creation etc.); the engine never executes shell commands.
class OperationEngine {
 public:
  OperationEngine();

  void register_operation(const OperationHandler& handler);

  // Executes an operation. Returns an OperationResult; denied when no handler
  // exists or the operation was already executed (idempotency key).
  OperationResult execute(const Operation& op);

  bool has_handler(const std::string& operation_type) const;

 private:
  std::map<std::string, OperationHandler> handlers_;
  std::map<std::string, std::string> idempotency_store_;
  mutable std::mutex mutex_;
};

}  // namespace loom::interaction