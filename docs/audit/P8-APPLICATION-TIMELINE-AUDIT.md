# P8 Application Activity & Timeline Audit

Date: 2026-12-21

## Scope

- Application lifecycle model (`AppRun`) and persistence.
- Lifecycle recovery after desktop restart and abnormal exit.
- Independent timeline interval model projected from real events.
- Timeline rendering: main line, per-application tracks, real time mapping.
- Timeline interaction: zoom, pan, interval selection, detail HUD.
- Interaction completion and context help verification.
- End-to-end X11 verification.

## Status Summary

| Item | Status |
| --- | --- |
| P8.1 Application activity model | DONE |
| P8.2 Lifecycle recovery | DONE |
| P8.3 Timeline data model | DONE |
| P8.4 Timeline visual expression | DONE |
| P8.5 Timeline interaction | DONE |
| P8.6 Interaction completion | DONE |
| P8.7 End-to-end tests A-G | DONE |
| P8.8 Performance and resources | DONE |
| P8.9 Delivery documentation | DONE |
| Final Firefox acceptance | BLOCKED (Firefox not installed) |

## Source Verification

Verified against the current branch source, not prior reports.

### P8.1 Application Activity Model — DONE

`AppRun` carries `activity_id`, `application_id`, `correlation_id`, `pid`,
`window_id`, `session_id`, `start_ms`, `end_ms`, `status`, `exit_reason`.
Every launch creates a new `activity_id`; launches are never merged by
application name. All three creation paths (`restore_app_runs`,
`poll_embedded_windows`, `embed_application`) fill the new fields.

### P8.2 Lifecycle Recovery — DONE

- `restore_app_runs()` loads all `app.lifecycle` events through a bounded
  time-range query instead of a fixed event count.
- `process_is_alive()` reads `/proc/<pid>/stat` and treats zombies as dead.
- `sync_embedded_applications()` distinguishes a closed window from an
  exited process: a closed window ends only that window interval, while an
  exited process ends every open interval for that PID.
- Abnormal exits are marked `Crashed` with a reason.

### P8.3 Timeline Data Model — DONE

New structures: `TimelineInterval`, `TimelineTrack`, `TimelineViewport`,
exposed through `timeline_intervals()`, `timeline_tracks()` and
`timeline_viewport()`. Intervals are projected from real events; open
intervals keep `end_ms == 0`.

`EventStore::load_events_range(start, end, out, event_type)` and
`load_events_by_type(type, n, out)` replace fixed-count reads. A
`loom_events_type_idx` index supports type-filtered queries.

### P8.4 Timeline Rendering — DONE

- Central main timeline with date, clock, range and zoom.
- One thin track per application below the main line.
- Intervals are full line segments whose length matches real run time.
- Running applications render as open intervals.
- All tracks share one time axis, so an instant maps to the same x
  everywhere.

### P8.5 Timeline Interaction — DONE

- Mouse wheel zoom, drag pan, current-time locator.
- Interval hit-testing takes priority over event markers.
- Selected interval is highlighted with a white border.
- HUD shows application, PID, window id, start, end, duration, status,
  exit reason and activity id.
- `timeline select <activity_id>` command added.

### P8.6 Interaction — DONE

Verified in a real X11 session:

- `app` + Tab lists `app`, `apps`, `approve`.
- Repeated Tab cycles candidates.
- `app ?` and `timeline ?` open context help in the header.
- No-match input leaves the buffer unchanged and shows no candidates.

### P8.7 End-to-End Tests — DONE

| Test | Result |
| --- | --- |
| A: single app start/stop | PASS |
| B: repeated launch produces independent intervals | PASS |
| C: xterm + vim on separate tracks | PASS |
| D: SIGKILL marks the run Crashed | PASS (`test_crash`) |
| E: desktop restart restores closed intervals | PASS (`test_recovery`) |
| F: >1000 events, old range still readable | PASS (`test_event_store`) |
| G: multi-window process keeps distinct intervals | PASS (`test_multiwin`) |

### P8.8 Performance and Resources — DONE

- Timeline refresh queries only the visible time range
  (`window_ms * 2`) through an indexed query.
- Startup recovery loads `app.lifecycle` once, outside the render loop.
- Long history is read by range, not by fixed count.
- Finished app intervals are cached (`finished_intervals`, rebuilt only
  when `app_runs_` changes) and binary-searched by the visible time range,
  so long histories do not rescan every interval on each refresh.
- Open runs are projected fresh each refresh (there are only a few).

## Modified Files

- `src/loom-platform/include/loom/platform/event_store.h`
- `src/loom-platform/src/event_store.cc`
- `src/loom-desktop/include/loom/desktop/desktop.h`
- `src/loom-desktop/src/desktop.cc`
- `tests/CMakeLists.txt`
- `tests/test_event_store.cc`
- `tests/test_timeline.cc` (new)
- `tests/test_crash.cc` (new)
- `tests/test_recovery.cc` (new)
- `src/loom-desktop/src/desktop_timeline.cc` (new)
- `src/loom-desktop/src/desktop_timeline_internal.h` (new)

## Test Commands

```
cd build && make loom-desktop -j$(nproc)
DISPLAY=:99 ctest --output-on-failure
```

## Test Output

```
100% tests passed, 0 tests failed out of 29
Total Test time (real) = 35.16 sec
```

## X11 Evidence

Screenshots under `/tmp/loom-p8b/`:

- `s2.png` xterm running, open interval.
- `s3.png` xterm and vim on separate tracks.
- `s4.png` interval selected, HUD detail visible.
- `s7.png` `app ?` context help.
- `s8.png` `timeline ?` context help.
- `s9.png` multi-candidate Tab cycling.
- `s11.png` both applications closed, intervals closed.
- `s12.png` restart restores both closed intervals.
- `s13.png` restored interval reports `Exited` / `user-close`.
- `s14.png` `timeline select` command selects the interval.

## Unfinished

- Firefox/Chromium is not installed, so the optional Firefox-specific
  timeline demonstration is not verified.
- TASK3 final acceptance steps 2-8 require Firefox and are therefore
  BLOCKED in this environment. The same lifecycle is verified with xterm,
  vim and the automated crash/recovery tests.
- `desktop.cc` is still large, but the timeline surface and its data model
  now live in `desktop_timeline.cc`.

## Next Phase

- Split the remaining command / embedding code out of `desktop.cc`.
- Add a dedicated multi-window crash test.
