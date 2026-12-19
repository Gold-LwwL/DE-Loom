// Unit tests for the P3 interaction layer: command parser, operation engine,
// and context shortcuts.
#include "loom/interaction/command_parser.h"
#include "loom/interaction/operation.h"
#include "loom/interaction/shortcuts.h"

#include <cstdio>
#include <string>

namespace {

int test_parser() {
  loom::interaction::CommandParser parser;
  bool ok = true;

  auto open = parser.parse("open task t1 top");
  ok = ok && open.ok && open.operation.type == "open" &&
       open.operation.targets.size() == 3 && open.operation.targets[0] == "task" &&
       open.operation.targets[1] == "t1" && open.operation.targets[2] == "top";

  auto search = parser.parse("search \"*.sh\" to box Network");
  ok = ok && search.ok && search.operation.type == "search" &&
       search.operation.targets.size() == 1 &&
       search.operation.targets[0] == "*.sh" &&
       search.operation.params["to"] == "box Network";

  auto attr = parser.parse("archive[7z]");
  ok = ok && attr.ok && attr.operation.type == "archive" &&
       attr.operation.params["ext"] == "7z";

  auto empty = parser.parse("   ");
  ok = ok && !empty.ok;

  std::printf("test_parser: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_engine() {
  loom::interaction::OperationEngine engine;
  engine.register_operation(loom::interaction::OperationHandler{
      "open", [](const loom::interaction::Operation& op) {
        return loom::interaction::OperationResult::accepted(op, "ok");
      }});

  loom::interaction::Operation op;
  op.operation_id = "op-1";
  op.type = "open";
  op.idempotency_key = "k-1";
  bool ok = engine.execute(op).success;
  // Duplicate idempotency key is denied.
  ok = ok && !engine.execute(op).success;
  // Unknown type is denied.
  loom::interaction::Operation unknown;
  unknown.operation_id = "op-2";
  unknown.type = "explode";
  ok = ok && !engine.execute(unknown).success;

  // A graphical (mouse) operation goes through the same engine.
  loom::interaction::Operation mouse;
  mouse.operation_id = "op-3";
  mouse.type = "open";
  mouse.origin = loom::interaction::OperationOrigin::Mouse;
  mouse.requested_by = "ui";
  ok = ok && engine.execute(mouse).success;

  std::printf("test_engine: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_permissions() {
  loom::interaction::OperationEngine engine;
  engine.register_operation(loom::interaction::OperationHandler{
      "open", [](const loom::interaction::Operation& op) {
        return loom::interaction::OperationResult::accepted(op, "ok");
      }});
  int events = 0;
  engine.set_event_sink(
      [&events](const loom::interaction::Operation&,
                const loom::interaction::OperationResult&) { ++events; });
  loom::interaction::Operation denied;
  denied.operation_id = "op-denied";
  denied.type = "open";
  denied.permission_scope = loom::interaction::PermissionScope::System;
  bool ok = !engine.execute(denied).success && events == 1;
  loom::interaction::Operation allowed;
  allowed.operation_id = "op-allowed";
  allowed.type = "open";
  allowed.permission_scope =
      loom::interaction::PermissionScope::LocalReversible;
  ok = ok && engine.execute(allowed).success && events == 2;
  ok = ok && engine.validate(allowed).success;
  std::printf("test_permissions: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_shortcuts() {
  loom::interaction::ShortcutRegistry registry;
  loom::interaction::Operation op;
  op.type = "open";
  registry.add_profile("desktop", {{"F1", op}, {"F2", op}});
  registry.add_profile("desktop", {{"F1", op}});  // conflict

  bool ok = registry.conflicts().size() == 1;
  auto resolved = registry.resolve("desktop", "F2");
  ok = ok && resolved.has_value() &&
       resolved->origin == loom::interaction::OperationOrigin::Shortcut &&
       resolved->context_id == "desktop";
  ok = ok && !registry.resolve("desktop", "F9").has_value();

  std::printf("test_shortcuts: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

}  // namespace

int main() {
  int rc = 0;
  rc |= test_parser();
  rc |= test_engine();
  rc |= test_permissions();
  rc |= test_shortcuts();
  return rc;
}