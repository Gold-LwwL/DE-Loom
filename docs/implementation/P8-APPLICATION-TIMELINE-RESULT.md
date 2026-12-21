# P8 Application Activity & Timeline Result

Date: 2026-12-21

## Summary

Application lifecycle, event persistence, timeline data model and timeline
rendering are connected end to end. Every launch is an independent activity;
the timeline projects real start and end times onto per-application tracks;
selecting an interval shows the real activity detail.

## Changes

### EventStore

- `load_events_range(start_ms, end_ms, out, event_type)` — bounded range
  query, optionally filtered by event type.
- `load_events_by_type(event_type, n, out)` — newest-first type query.
- `loom_events_type_idx` index on `event_type`.

### Desktop model

- `AppRun` gains `application_id` and `correlation_id`; all three creation
  paths fill them.
- `TimelineInterval`, `TimelineTrack`, `TimelineViewport` structures and
  `timeline_intervals()`, `timeline_tracks()`, `timeline_viewport()`
  accessors.
- `process_is_alive()` uses `/proc/<pid>/stat` and treats zombies as dead.
- `restore_app_runs()` loads `app.lifecycle` by time range.
- `sync_embedded_applications()` separates window close from process exit.
- `refresh_timeline_panel()` uses the range query and projects runs into
  per-application spans.
- Interval hit-testing, `timeline_select_interval` operation, white
  selection border and detail HUD.
- `timeline select <activity_id>` command.
- Finished app intervals are cached and binary-searched by the visible
  time range, so long histories are not rescanned on each refresh.
- Timeline surface and data model split into `desktop_timeline.cc`.

## Verification

- `DISPLAY=:99 ctest`: 29/29 passed.
- Real X11 session on `:99` with `loom-desktop`:
  - xterm and vim each render an independent track.
  - Clicking an interval shows PID, window id, start, end, duration,
    status, exit reason and activity id.
  - Closing both applications closes both intervals.
  - Restarting the desktop restores both intervals as `Exited`.
  - `app ?`, `timeline ?`, Tab completion and no-match handling work.
  - `test_recovery` covers normal close, SIGKILL and repeated launches
    across a desktop restart.

## Known Limits

- TASK3 final acceptance requires Firefox. Firefox/Chromium is not installed
  and cannot be downloaded in this environment, so that specific acceptance
  is BLOCKED. The same lifecycle is verified with xterm, vim, crash recovery
  and restart recovery.
- Firefox/Chromium is not installed, so the optional Firefox-specific
  timeline demonstration is not verified.
- `desktop.cc` still contains the command and embedding code; only the
  timeline surface and data model were split out.
