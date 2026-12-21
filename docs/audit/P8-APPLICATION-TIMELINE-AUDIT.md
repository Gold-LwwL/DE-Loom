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

## Source Verification

Verified against the current branch source, not prior reports.

### P8.1 Application Activity Model

`AppRun` now carries `activity_id`, `application_id`, `correlation_id`,
`pid`, `window_id`, `session_id`, `start_ms`, `end_ms`, `status`,
`exit_reason`. Every launch creates a new `activity_id`; launches are never
merged by application name.

### P8.2 Lifecycle Recovery

- `restore_app_runs()` loads all `app.lifecycle` events through a bounded
  time-range query instead of a fixed event count.
- `process_is_alive()` reads `/proc/<pid>/stat` and treats zombies as dead.
- `sync_embedded_applications()` distinguishes a closed window from an
  exited process: a closed window ends only that window interval, while an
  exited process ends every open interval for that PID.
- Abnormal exits are marked `Crashed` with a reason.

### P8.3 Timeline Data Model

New structures: `TimelineInterval`, `TimelineTrack`, `TimelineViewport`,
exposed through `timeline_intervals()`, `timeline_tracks()` and
`timeline_viewport()`. Intervals are projected from real events; open
intervals keep `end_ms == 0`.

`EventStore::load_events_range(start, end, out, event_type)` and
`load_events_by_type(type, n, out)` replace fixed-count reads. A
`loom_events_type_idx` index supports type-filtered queries.

### P8.4 Timeline Rendering

- Central main timeline with date, clock, range and zoom.
- One thin track per application below the main line.
- Intervals are full line segments whose length matches real run time.
- Running applications render as open intervals.
- All tracks share one time axis, so an instant maps to the same x
  everywhere.

### P8.5 Timeline Interaction

- Mouse wheel zoom, drag pan, current-time locator.
- Interval hit-testing takes priority over event markers.
- Selected interval is highlighted with a white border.
- HUD shows application, PID, window id, start, end, duration, status,
  exit reason and activity id.
- `timeline select <activity_id>` command added.

### P8.6 Interaction

Verified in a real X11 session:

- `app` + Tab lists `app`, `apps`, `approve`.
- Repeated Tab cycles candidates.
- `app ?` and `timeline ?` open context help in the header.
- No-match input leaves the buffer unchanged and shows no candidates.

### P8.7 End-to-End Tests

| Test | Result |
| --- | --- |
| A: single app start/stop | Pass |
| B: repeated launch produces independent intervals | Pass |
| C: xterm + vim on separate tracks | Pass |
| D: SIGKILL marks the run Crashed | Pass (`test_crash`) |
| E: desktop restart restores closed intervals | Pass |

### P8.8 Performance

Timeline refresh queries only the visible time range
(`window_ms * 2`) through an indexed query. Startup recovery loads
`app.lifecycle` once, outside the render loop.

## Automated Tests

`DISPLAY=:99 ctest`: 27/27 passed.

## Real X11 Evidence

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
