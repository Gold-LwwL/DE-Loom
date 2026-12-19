# Phase 1 Task Lifecycle Acceptance

Date: 2026-12-19

## Scope

- Unified `SessionRuntime` assembly through `ApplicationRuntime`.
- Desktop command path: `request` -> Brain proposal -> `approve` -> `run`.
- Scheduler executes only user-approved tasks.
- Worker returns a real summary result without shell execution.
- Events persist with `correlation_id` / `causation_id`.
- Timeline renders request, proposal, creation, approval, scheduling,
  worker start, worker completion and task completion.

## Real X11 Evidence

- Screenshot: `docs/validation/logs/task-lifecycle-e2e.png`
- Desktop: `build/tools/loom-desktop`
- Test: `build/tests/test_desktop_e2e`
- Result: `desktop_e2e_test OK`

## Persisted Lifecycle

Task `task-1` reached `completed`. The event chain contains:

- `desktop.request`
- `brain.request.received`
- `task.created`
- `brain.task.proposed`
- `task.transition` (approved)
- `scheduler.submitted`
- `scheduler.running`
- `worker.started`
- `worker.completed`
- `scheduler.completed`

## Automated Tests

`ctest` result: 22/22 passed.
