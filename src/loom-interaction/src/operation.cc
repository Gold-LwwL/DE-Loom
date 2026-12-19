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

void OperationEngine::set_permission_checker(PermissionChecker checker) {
  std::lock_guard<std::mutex> lock(mutex_);
  permission_checker_ = std::move(checker);
}

void OperationEngine::set_event_sink(EventSink sink) {
  std::lock_guard<std::mutex> lock(mutex_);
  event_sink_ = std::move(sink);
}

bool OperationEngine::permitted(const Operation& op) const {
  if (!permission_checker_) {
    return op.permission_scope != PermissionScope::Credential &&
           op.permission_scope != PermissionScope::System &&
           op.permission_scope != PermissionScope::Network;
  }
  return permission_checker_(op);
}

void OperationEngine::emit(const Operation& op, const OperationResult& result) {
  if (!event_sink_) {
    return;
  }
  event_sink_(op, result);
}

OperationResult OperationEngine::validate(const Operation& op) {
  OperationResult result;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (handlers_.count(op.type) == 0) {
      result = OperationResult::denied("no handler for operation type '" +
                                       op.type + "'");
      emit(op, result);
      return result;
    }
  }
  if (!permitted(op)) {
    result = OperationResult::denied("permission denied for operation type '" +
                                     op.type + "'");
    emit(op, result);
    return result;
  }
  result.success = true;
  result.status = "valid";
  return result;
}

bool OperationEngine::has_handler(const std::string& operation_type) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return handlers_.count(operation_type) > 0;
}

OperationResult OperationEngine::execute(const Operation& op) {
  OperationResult validation = validate(op);
  if (!validation.success) {
    return validation;
  }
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
      OperationResult denied = OperationResult::denied(
          "no handler for operation type '" + op.type + "'");
      emit(op, denied);
      return denied;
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
  emit(op, result);
  return result;
}

}  // namespace loom::interaction
