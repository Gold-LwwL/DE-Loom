# Phase 1 Integration Plan

Date: 2026-12-22
Branch: `feature/p0-validation`
Task: `TASK0.md`

## Goal

Connect the existing Desktop, Interaction, Brain, Object, Task, Scheduler,
Worker, EventStore and Timeline modules into one runnable desktop runtime and
prove the complete task lifecycle in a real X11 session.

## Phases

1. Runtime assembly
   - `src/loom-desktop/src/session_runtime.cc`
   - `src/loom-desktop/src/bootstrap.cc`
   - `src/loom-runtime/`
   - Register modules once, define initialization order, isolate failures,
     expose health state and shut down in reverse dependency order.

2. Interaction and Brain
   - `src/loom-interaction/`
   - `src/loom-brain/`
   - `src/loom-desktop/src/desktop.cc`
   - Route commands, shortcuts and mouse actions through `OperationEngine`;
     Brain creates proposals or questions and never executes shell commands.

3. Object and Spatial
   - `src/loom-object/`
   - `src/loom-graphics3d/`
   - Keep real Object IDs, persist spatial transforms and relations, and use
     the same object reference for navigation, context and 3D selection.

4. Task, Scheduler and Worker
   - `src/loom-task/`
   - `src/loom-schedule/`
   - `src/loom-desktop/src/desktop.cc`
   - Brain creates Draft tasks; user approval moves them to executable state;
     Scheduler runs only approved tasks; `ObjectLookupWorker` performs a real
     object/task lookup and returns a result through events.

5. Event and Timeline
   - `src/loom-platform/src/event_store.cc`
   - `src/loom-desktop/src/desktop_timeline.cc`
   - Persist request, proposal, creation, approval, scheduling, worker start,
     worker completion and task completion events with correlation and
     causation IDs.

6. End-to-end verification
   - `tests/test_desktop_e2e.cc`
   - `tests/test_recovery.cc`
   - `tests/test_timeline.cc`
   - `tests/test_app_lifecycle.cc`
   - Run the real desktop on X11 and verify the lifecycle, restart recovery,
     application intervals and timeline rendering.

## Acceptance Matrix

| Area | Acceptance |
| --- | --- |
| Runtime | Modules initialize once, report health, fail independently and shut down safely. |
| Operation | Commands, shortcuts and mouse actions use the same OperationEngine. |
| Brain | Requests become proposals or questions; Brain does not execute shell commands. |
| Object | Object IDs, spatial transforms and relations persist across restarts. |
| Task | Draft -> Approved -> Running -> Completed/Failed/Timeout/Cancelled. |
| Events | Lifecycle events persist with correlation and causation IDs. |
| Timeline | Real application intervals and task events render on a shared time axis. |
| E2E | The complete request-to-completion flow works in the running desktop. |

## Evidence

- `docs/validation/PHASE1-INTEGRATION-REPORT.md`
- `docs/validation/PHASE1-E2E-RESULT.md`
- `docs/audit/TASK-LIFECYCLE-RESULT.md`
- `docs/audit/P8-APPLICATION-TIMELINE-AUDIT.md`
