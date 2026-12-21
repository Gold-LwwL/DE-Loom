# Phase 1 End-to-End Result

Date: 2026-12-22
Branch: `feature/p0-validation`
Task: `TASK0.md`

## Scenario

1. Start `loom-desktop`.
2. Enter command mode.
3. Submit a supported task request.
4. Brain receives the request.
5. Brain creates a Draft task.
6. Desktop shows the proposal.
7. User approves the task.
8. Task state changes.
9. Scheduler receives the task.
10. Worker executes the minimal lookup.
11. Worker returns a result.
12. Task state becomes Completed.
13. Timeline shows the lifecycle.
14. Restart and query task/event history.

## Result

PASS. The flow is implemented in the running desktop, not only in a CLI tool.

- Automated E2E: `test_desktop_e2e` -> `desktop_e2e_test OK`
- Real X11 evidence: `docs/audit/TASK-LIFECYCLE-RESULT.md`
- Screenshot: `docs/validation/logs/task-lifecycle-e2e.png`
- Persisted events: `desktop.request`, `brain.request.received`,
  `task.created`, `brain.task.proposed`, `task.transition`,
  `scheduler.submitted`, `scheduler.running`, `worker.started`,
  `worker.completed`, `scheduler.completed`

## Restart

`test_recovery` covers normal close, abnormal exit, repeated launches and
desktop restart. The task/event history remains queryable after restart.

## Notes

- The E2E test uses the real `SessionRuntime`, `Brain`, `Scheduler`,
  `ObjectLookupWorker`, `TaskStore` and `EventStore`.
- No mock data is used to claim completion.
- Firefox-specific and multi-monitor hardware checks remain environment
  limitations and are not counted as passes.
