#include "loom/interaction/operation.h"

#include <mutex>

namespace loom::interaction {

const char* to_string(OperationOrigin origin) {
  switch (origin) {
    case OperationOrigin::Command: return "command";
    case OperationOrigin::Shortcut: return "shortcut";
    case OperationOrigin::Mouse: return "mouse";
    case OperationOrigin::DragDrop: return "drag_drop";
    case OperationOrigin::AiProposal: return "ai_proposal";
  }
  return "unknown";
}

const char* to_string(PermissionScope scope) {
  switch (scope) {
    case PermissionScope::ReadOnly: return "read_only";
    case PermissionScope::LocalReversible: return "local_reversible";
    case PermissionScope::LocalIrreversible: return "local_irreversible";
    case PermissionScope::Network: return "network";
    case PermissionScope::System: return "system";
    case PermissionScope::Credential: return "credential";
  }
  return "unknown";
}

OperationResult OperationResult::accepted(const Operation& op,
                                           const std::string& output) {
  OperationResult result;
  result.success = true;
  result.status = "accepted";
  result.output = output;
  return result;
}

OperationResult OperationResult::denied(const std::string& reason) {
  OperationResult result;
  result.success = false;
  result.status = "denied";
  result.error = reason;
  return result;
}

OperationEngine::OperationEngine() = default;

void OperationEngine::register_operation(const OperationHandler& handler) {
  handlers_[handler.operation_type] = handler;
}

bool OperationEngine::has_handler(const std::string& operation_type) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return handlers_.count(operation_type) > 0;
}

OperationResult OperationEngine::execute(const Operation& op) {
  const std::string key = op.idempotency_key.empty()
                             ? op.operation_id + ":" + op.type
                             : op.idempotency_key;
  OperationHandler handler;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!key.empty() && idempotency_store_.count(key) > 0) {
      return OperationResult::denied("idempotent operation already executed");
    }
    const auto it = handlers_.find(op.type);
    if (it == handlers_.end()) {
      return OperationResult::denied("no handler for operation type '" + op.type + "'");
    }
    handler = it->second;
  }
  // Run user handlers outside the engine lock: handlers may re-enter the
  // engine (for example through Brain request validation).
  auto result = handler.action(op);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!key.empty() && idempotency_store_.count(key) == 0) {
      idempotency_store_[key] = op.operation_id;
    }
  }
  const std::string status = result.status == "accepted" ? "accepted" : "produced";
  return result;
}

}  // namespace loom::interaction
