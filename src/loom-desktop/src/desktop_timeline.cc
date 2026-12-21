#include "loom/desktop/desktop.h"

#include "desktop_timeline_internal.h"

#include "loom/platform/event_store.h"
#include "loom/task/task_store.h"

#include <X11/Xlib.h>

#include <pango/pangocairo.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace loom::desktop {

namespace timeline_detail {

std::string format_clock_ms(int64_t timestamp_ms, bool with_seconds) {
  const time_t seconds = static_cast<time_t>(timestamp_ms / 1000);
  struct tm local {};
  localtime_r(&seconds, &local);
  char buffer[32];
  if (with_seconds) {
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d:%02d", local.tm_hour,
                  local.tm_min, local.tm_sec);
  } else {
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d", local.tm_hour,
                  local.tm_min);
  }
  return buffer;
}

std::string format_timeline_day(int64_t timestamp_ms, const char* style) {
  const time_t seconds = static_cast<time_t>(timestamp_ms / 1000);
  struct tm local {};
  localtime_r(&seconds, &local);
  char buffer[40];
  if (std::strcmp(style, "week") == 0) {
    static const char* kWeekdays[7] = {"周日", "周一", "周二", "周三",
                                        "周四", "周五", "周六"};
    std::snprintf(buffer, sizeof(buffer), "%s", kWeekdays[local.tm_wday]);
  } else if (std::strcmp(style, "date") == 0) {
    std::snprintf(buffer, sizeof(buffer), "%02d-%02d", local.tm_mon + 1,
                  local.tm_mday);
  } else if (std::strcmp(style, "month") == 0) {
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d", local.tm_year + 1900,
                  local.tm_mon + 1);
  } else {
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d",
                  local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
  }
  return buffer;
}

}  // namespace timeline_detail

using timeline_detail::format_clock_ms;
using timeline_detail::format_timeline_day;

void LoomDesktop::update_timeline_hud() {
  if (spatial_panels_.size() <= kTimelineIndex) {
    return;
  }
  SpatialPanelState& panel = spatial_panels_[kTimelineIndex];
  if (!panel.enabled || panel.renderer == nullptr) {
    return;
  }

  std::string text;
  if (!timeline_.initialized) {
    text = "时间轴 · 等待事件…";
  } else if (!timeline_.selected_interval_id.empty()) {
    // P8.5: show the selected activity interval details.
    const AppRun* found = nullptr;
    for (const AppRun& run : app_runs_) {
      if (run.activity_id == timeline_.selected_interval_id) {
        found = &run;
        break;
      }
    }
    if (found != nullptr) {
      const int64_t wall_now =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count();
      const int64_t end_ms = found->end_ms > 0 ? found->end_ms : wall_now;
      const int64_t duration_s =
          std::max<int64_t>(0, (end_ms - found->start_ms) / 1000);
      char line[320];
      std::snprintf(
          line, sizeof(line),
          "%s · PID %d · 窗口 0x%lx · %s→%s · %lld秒 · %s · %s · %s",
          found->label.c_str(), static_cast<int>(found->pid),
          static_cast<unsigned long>(found->window_id),
          format_clock_ms(found->start_ms, false).c_str(),
          found->end_ms > 0 ? format_clock_ms(found->end_ms, false).c_str()
                            : "运行中",
          static_cast<long long>(duration_s), found->status.c_str(),
          found->exit_reason.empty() ? "-" : found->exit_reason.c_str(),
          found->activity_id.c_str());
      text = line;
    }
  } else if (!timeline_.selected_event_id.empty()) {
    const loom::platform::EventEnvelope* found = nullptr;
    for (const auto& event : timeline_.events) {
      if (event.event_id == timeline_.selected_event_id) {
        found = &event;
        break;
      }
    }
    if (found != nullptr) {
      const char* severity = "info";
      switch (found->severity) {
        case loom::platform::Severity::Warning:
          severity = "warn";
          break;
        case loom::platform::Severity::Error:
          severity = "error";
          break;
        case loom::platform::Severity::Critical:
          severity = "crit";
          break;
        default:
          break;
      }
      char line[128];
      std::snprintf(line, sizeof(line), "%s · %s · %s · %s",
                    found->event_type.c_str(), found->source_id.c_str(),
                    severity,
                    format_clock_ms(found->occurred_at_ms, true).c_str());
      text = line;
    }
  }
  if (text.empty()) {
    const int window_seconds = static_cast<int>(timeline_.window_ms / 1000);
    const char* mode = timeline_.replay ? "回放" : "实时";
    char line[96];
    std::snprintf(line, sizeof(line),
                  "时间轴 · %s · 窗口 %d 分钟", mode, window_seconds / 60);
    text = line;
    if (!timeline_.events.empty()) {
      const loom::platform::EventEnvelope& last = timeline_.events.back();
      if (last.event_type.rfind("desktop.", 0) == 0) {
        text += " · 最近 " + last.payload;
      }
    }
  }
  std::vector<uint8_t> rgba;
  int width = 0;
  int height = 0;
  if (make_label_texture(text, rgba, width, height)) {
    panel.renderer->set_hud_texture(rgba.data(), width, height);
  }
}

void LoomDesktop::refresh_timeline_panel(bool force) {
  if (spatial_panels_.size() <= kTimelineIndex) {
    return;
  }
  SpatialPanelState& panel = spatial_panels_[kTimelineIndex];
  if (!panel.enabled || panel.renderer == nullptr) {
    return;
  }

  const auto now = std::chrono::steady_clock::now();
  const int64_t interval = timeline_.replay ? 200 : 500;
  if (!force && timeline_.initialized &&
      std::chrono::duration_cast<std::chrono::milliseconds>(
          now - timeline_.last_refresh)
              .count() < interval) {
    return;
  }

  const int64_t wall_now =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count();
  // P8.3: query by time range instead of a fixed event count so long
  // histories are never truncated and old data stays readable.
  const int64_t range_center =
      timeline_.replay ? static_cast<int64_t>(timeline_.replay_cursor_ms)
                       : wall_now;
  const int64_t range_ms =
      std::max<int64_t>(kTimelineDefaultWindowMs, timeline_.window_ms * 2);
  std::vector<loom::platform::EventEnvelope> events;
  if (event_store_ != nullptr) {
    event_store_->load_events_range(range_center - range_ms,
                                    range_center + range_ms, events);
  }
  std::sort(events.begin(), events.end(),
            [](const loom::platform::EventEnvelope& a,
               const loom::platform::EventEnvelope& b) {
              return a.occurred_at_ms < b.occurred_at_ms;
            });

  if (task_store_ != nullptr) {
    tasks_ = task_store_->load_all();
  }

  timeline_.last_refresh = now;

  int64_t latest = events.empty() ? 0 : events.back().occurred_at_ms;
  for (const loom::task::Task& task : tasks_) {
    latest = std::max(latest, task.created_at_ms);
    latest = std::max(latest, task.updated_at_ms);
  }
  // The live view follows wall-clock time so markers drift left as time
  // passes; replay mode keeps the user's cursor instead.
  const int64_t anchor = std::max(latest, wall_now);
  if (!timeline_.initialized) {
    timeline_.center_ms = anchor;
    timeline_.replay_cursor_ms = static_cast<double>(anchor);
    timeline_.initialized = true;
  } else if (!timeline_.replay) {
    timeline_.center_ms = anchor;
  }

  // Five divisions: left three are the past, right two are the future.
  // "Now" therefore sits at 3/5 of the window width.
  const bool replaying = timeline_.replay;
  const int64_t view_left =
      replaying ? timeline_.center_ms - timeline_.window_ms / 2
                : anchor - timeline_.window_ms * 3 / 5;
  const auto time_to_norm = [view_left, this](int64_t timestamp) {
    return static_cast<double>(timestamp - view_left) /
           static_cast<double>(std::max<int64_t>(1, timeline_.window_ms));
  };
  const int64_t cursor =
      replaying ? static_cast<int64_t>(timeline_.replay_cursor_ms) : anchor;

  // Multi-track timeline: lane 0 is the central main timeline (system,
  // tasks and configuration events); every application gets its own thin
  // track below it. All tracks share one time axis, so the same instant maps
  // to the same horizontal position everywhere.
  std::vector<std::string> app_tracks;
  for (const AppRun& run : app_runs_) {
    if (std::find(app_tracks.begin(), app_tracks.end(), run.label) ==
        app_tracks.end()) {
      app_tracks.push_back(run.label);
    }
  }
  const std::size_t kMaxAppTracks = 8;
  const std::size_t visible_app_tracks =
      std::min(app_tracks.size(), kMaxAppTracks);
  const int lane_count = static_cast<int>(1 + visible_app_tracks);
  timeline_.lane_count = lane_count;

  timeline_.marks.clear();
  for (const loom::platform::EventEnvelope& event : events) {
    const double norm = time_to_norm(event.occurred_at_ms);
    if (norm < 0.0 || norm > 1.0) {
      continue;
    }
    TimelineViewState::MarkState mark;
    mark.x = norm;
    mark.lane = 0;
    const int severity = static_cast<int>(event.severity);
    mark.color = severity >= 2 ? 2 : (severity == 1 ? 1 : 0);
    mark.shape = 0;
    timeline_.marks.push_back(mark);
  }

  struct Span {
    double x0 = 0.0;
    double x1 = 0.0;
    int lane = 0;
    int color = 0;
    std::string label;
    bool outline = false;
    std::string interval_id;
    std::string activity_id;
    std::string source_type;
  };
  std::vector<Span> spans;

  // Application runs become real intervals on their own track. Each launch
  // is a separate interval; a still-running app extends to "now".
  for (const AppRun& run : app_runs_) {
    const std::size_t track =
        static_cast<std::size_t>(
            std::find(app_tracks.begin(), app_tracks.end(), run.label) -
            app_tracks.begin());
    if (track >= visible_app_tracks) {
      continue;
    }
    const double start = time_to_norm(run.start_ms);
    const double end = time_to_norm(run.end_ms > 0 ? run.end_ms : wall_now);
    if (end < 0.0 || start > 1.0) {
      continue;
    }
    Span span;
    span.x0 = std::max(0.0, start);
    span.x1 = std::min(1.0, std::max(end, start + 0.01));
    span.lane = static_cast<int>(track + 1);
    span.color = 1;
    span.label = run.label;
    span.interval_id = run.activity_id;
    span.activity_id = run.activity_id;
    span.source_type = "app";
    spans.push_back(span);
  }

  // Executed tasks follow their timestamp on the main timeline; planned work
  // (ready/approved) becomes an outlined interval in the future divisions.
  int planned_slot = 0;
  const std::size_t task_count =
      std::min(tasks_.size(), static_cast<std::size_t>(24));
  for (std::size_t index = 0; index < task_count; ++index) {
    const loom::task::Task& task = tasks_[index];
    switch (task.state) {
      case loom::task::TaskState::Running:
      case loom::task::TaskState::Completed:
      case loom::task::TaskState::Failed:
      case loom::task::TaskState::Timeout:
      case loom::task::TaskState::Cancelled: {
        const double norm = time_to_norm(task.updated_at_ms);
        if (norm >= 0.0 && norm <= 1.0) {
          TimelineViewState::MarkState mark;
          mark.x = norm;
          mark.lane = 0;
          mark.color = task.state == loom::task::TaskState::Running
                           ? 1
                           : (task.state == loom::task::TaskState::Completed
                                  ? 0
                                  : 2);
          mark.shape = 1;
          timeline_.marks.push_back(mark);
        }
        break;
      }
      default: {
        Span span;
        span.x0 = 0.62 + 0.06 * (planned_slot++ % 4);
        span.x1 = std::min(1.0, span.x0 + 0.05);
        span.lane = 0;
        span.color = 0;
        span.outline = true;
        span.label = task.description;
        if (span.label.size() > 12) {
          span.label.resize(12);
        }
        span.interval_id = "task-" + task.task_id;
        span.activity_id = task.task_id;
        span.source_type = "task";
        spans.push_back(span);
        break;
      }
    }
  }

  // Expose the spans for pointer hit-testing (P8.5).
  timeline_.spans.clear();
  for (const Span& span : spans) {
    TimelineViewState::SpanState state;
    state.x0 = span.x0;
    state.x1 = span.x1;
    state.lane = span.lane;
    state.color = span.color;
    state.outline = span.outline;
    state.label = span.label;
    state.interval_id = span.interval_id;
    state.activity_id = span.activity_id;
    state.source_type = span.source_type;
    timeline_.spans.push_back(state);
  }

  XWindowAttributes surface_attrs = {};
  int surface_w = 0;
  int surface_h = 0;
  if (XGetWindowAttributes(display_.display(), panel.renderer->window(),
                           &surface_attrs) != 0 &&
      surface_attrs.width > 0 && surface_attrs.height > 0) {
    surface_w = surface_attrs.width;
    surface_h = surface_attrs.height;
  } else {
    surface_w = std::max(1, layout_[kTimelineIndex].w);
    surface_h = std::max(1, layout_[kTimelineIndex].h);
  }
  if (surface_w > 0 && surface_h > 0) {
    cairo_surface_t* surface = cairo_image_surface_create(
        CAIRO_FORMAT_ARGB32, surface_w, surface_h);
    cairo_t* cr = cairo_create(surface);
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* desc = pango_font_description_new();
    pango_font_description_set_family(desc, "Noto Sans CJK SC");
    pango_font_description_set_size(desc, font_size_ * PANGO_SCALE);
    pango_layout_set_font_description(layout, desc);

    const double margin = 6.0;
    const double label_col = 68.0;
    const double top_h = 30.0;
    const double bottom_h = 14.0;
    const double x0 = margin + label_col;
    const double x1 = surface_w - margin;
    const double y0 = margin + top_h;
    const double y1 = surface_h - margin - bottom_h;
    const double lane_h = (y1 - y0) / std::max(1, lane_count);
    auto lane_y = [y0, lane_h](int lane) {
      return y0 + lane_h * (static_cast<double>(lane) + 0.5);
    };
    auto norm_to_px = [x0, x1](double norm) {
      return x0 + (x1 - x0) * std::max(0.0, std::min(1.0, norm));
    };
    // align: 0 = left, 1 = right, 2 = center.
    auto draw_text = [&](double x, double y, const std::string& text,
                         double red, double green, double blue, double alpha,
                         int align) {
      pango_layout_set_text(layout, text.c_str(), -1);
      int text_w = 0;
      int text_h = 0;
      pango_layout_get_pixel_size(layout, &text_w, &text_h);
      double draw_x = x;
      if (align == 1) {
        draw_x = x - text_w;
      } else if (align == 2) {
        draw_x = x - text_w / 2;
      }
      cairo_set_source_rgba(cr, red, green, blue, alpha);
      cairo_move_to(cr, draw_x, y - text_h / 2);
      pango_cairo_show_layout(cr, layout);
    };

    const double now_norm = replaying ? time_to_norm(cursor) : 0.6;
    const double now_px = norm_to_px(now_norm);

    // Five divisions: left three are the past, right two the future.
    cairo_set_source_rgba(cr, 0.55, 0.70, 0.95, 0.35);
    cairo_set_line_width(cr, 1.0);
    for (int index = 1; index < 5; ++index) {
      const double x = x0 + (x1 - x0) * index / 5.0;
      cairo_move_to(cr, x, y0);
      cairo_line_to(cr, x, y1);
    }
    cairo_stroke(cr);

    // Main timeline: highest visual weight (thick line + bright markers).
    const double main_y = lane_y(0);
    cairo_set_source_rgba(cr, 0.35, 0.75, 1.0, 0.95);
    cairo_set_line_width(cr, 3.0);
    cairo_move_to(cr, margin, main_y);
    cairo_line_to(cr, x1, main_y);
    cairo_stroke(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.35, 0.75, 1.0, 0.95);
    cairo_arc(cr, margin + 7.0, main_y, 4.0, 0.0, 2.0 * M_PI);
    cairo_fill(cr);
    draw_text(margin + 14.0, main_y, "主时间线", 0.55, 0.85, 1.0, 0.95, 0);

    // Application tracks: one thin line per application.
    for (std::size_t track = 0; track < visible_app_tracks; ++track) {
      const double y = lane_y(static_cast<int>(track + 1));
      cairo_set_source_rgba(cr, 0.40, 0.90, 0.62, 0.30);
      cairo_set_line_width(cr, 1.5);
      cairo_move_to(cr, margin, y);
      cairo_line_to(cr, x1, y);
      cairo_stroke(cr);
      cairo_set_source_rgba(cr, 0.40, 0.90, 0.62, 0.95);
      cairo_arc(cr, margin + 7.0, y, 2.5, 0.0, 2.0 * M_PI);
      cairo_fill(cr);
      std::string label = app_tracks[track];
      if (label.size() > 10) {
        label.resize(10);
      }
      draw_text(margin + 14.0, y, label, 0.55, 0.92, 0.70, 0.95, 0);
    }
    if (app_tracks.size() > visible_app_tracks) {
      draw_text(margin + 14.0, y1 + 2.0,
                "+" + std::to_string(app_tracks.size() - visible_app_tracks) +
                    " 更多应用",
                0.6, 0.7, 0.85, 0.8, 0);
    }

    draw_text((x0 + now_px) / 2.0, margin + 2.0, "过去 · 3/5", 0.75, 0.82,
              0.95, 0.9, 2);
    draw_text(now_px + (x1 - now_px) / 2.0, margin + 2.0, "未来 · 2/5",
              0.85, 0.75, 1.0, 0.9, 2);

    for (const Span& span : spans) {
      const double sx0 = norm_to_px(span.x0);
      const double sx1 = norm_to_px(span.x1);
      const double y = lane_y(span.lane);
      const double height =
          span.lane == 0 ? std::max(5.0, lane_h * 0.55)
                         : std::max(4.0, lane_h * 0.45);
      const double red = span.lane == 0 ? 0.35 : 0.40;
      const double green = span.lane == 0 ? 0.75 : 0.90;
      const double blue = span.lane == 0 ? 1.00 : 0.62;
      cairo_set_source_rgba(cr, red, green, blue,
                            span.outline ? 0.18 : 0.35);
      cairo_rectangle(cr, sx0, y - height / 2.0, std::max(2.0, sx1 - sx0),
                      height);
      cairo_fill(cr);
      cairo_set_source_rgba(cr, red, green, blue, 0.95);
      cairo_set_line_width(cr, span.lane == 0 ? 1.5 : 1.0);
      if (span.outline) {
        const double dashes[2] = {3.0, 3.0};
        cairo_set_dash(cr, dashes, 2, 0.0);
      }
      cairo_rectangle(cr, sx0, y - height / 2.0, std::max(2.0, sx1 - sx0),
                      height);
      cairo_stroke(cr);
      cairo_set_dash(cr, nullptr, 0, 0.0);
      if (!timeline_.selected_interval_id.empty() &&
          span.interval_id == timeline_.selected_interval_id) {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.9);
        cairo_set_line_width(cr, 2.0);
        cairo_rectangle(cr, sx0 - 2.0, y - height / 2.0 - 2.0,
                        std::max(2.0, sx1 - sx0) + 4.0, height + 4.0);
        cairo_stroke(cr);
        cairo_set_line_width(cr, 1.0);
      }
      if (sx1 - sx0 > 26.0 && !span.label.empty()) {
        draw_text(sx0 + 3.0, y, span.label, 0.92, 0.96, 1.0, 0.95, 0);
      }
    }

    const double severity_rgb[3][3] = {{0.35, 0.68, 1.00},
                                        {1.00, 0.82, 0.30},
                                        {1.00, 0.38, 0.42}};
    for (std::size_t index = 0; index < timeline_.marks.size(); ++index) {
      const TimelineViewState::MarkState& mark = timeline_.marks[index];
      const double x = norm_to_px(mark.x);
      // Small vertical stagger keeps dense event clusters readable.
      const double y =
          lane_y(mark.lane) + (static_cast<int>(index % 3) - 1) * 3.0;
      const double size = 5.0;
      const double* color =
          severity_rgb[std::max(0, std::min(2, mark.color))];
      const bool selected =
          index < timeline_.events.size() &&
          !timeline_.selected_event_id.empty() &&
          timeline_.events[index].event_id == timeline_.selected_event_id;
      cairo_set_source_rgba(cr, color[0], color[1], color[2], 0.95);
      if (mark.shape == 1) {
        cairo_move_to(cr, x, y - size);
        cairo_line_to(cr, x + size, y);
        cairo_line_to(cr, x, y + size);
        cairo_line_to(cr, x - size, y);
        cairo_close_path(cr);
        cairo_fill(cr);
      } else {
        cairo_arc(cr, x, y, size, 0.0, 2.0 * M_PI);
        cairo_fill(cr);
      }
      if (selected) {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.9);
        cairo_set_line_width(cr, 1.5);
        cairo_arc(cr, x, y, size + 3.0, 0.0, 2.0 * M_PI);
        cairo_stroke(cr);
      }
    }

    cairo_set_source_rgba(cr, 0.92, 0.97, 1.0, 0.9);
    cairo_set_line_width(cr, 2.0);
    cairo_move_to(cr, now_px, y0);
    cairo_line_to(cr, now_px, y1);
    cairo_stroke(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, now_px - 5.0, margin + top_h - 2.0);
    cairo_line_to(cr, now_px + 5.0, margin + top_h - 2.0);
    cairo_line_to(cr, now_px, margin + top_h + 6.0);
    cairo_close_path(cr);
    cairo_fill(cr);
    const std::string time_text =
        format_timeline_day(cursor, "full") + " " +
        format_timeline_day(cursor, "week") + " " +
        format_clock_ms(cursor, true);
    draw_text(now_px, y1 + bottom_h - 2.0, time_text, 0.92, 0.97, 1.0, 0.95,
              2);
    const int64_t kDayMs = 24 * 60 * 60 * 1000;
    for (int index = 0; index < 5; ++index) {
      const int64_t seg_start =
          view_left + timeline_.window_ms * index / 5;
      const int64_t seg_end =
          view_left + timeline_.window_ms * (index + 1) / 5;
      // Divisions with content show a clock time; empty divisions fall back
      // to day / week / month so the calendar scale stays readable.
      bool has_content = false;
      for (const loom::platform::EventEnvelope& event : events) {
        if (event.occurred_at_ms >= seg_start &&
            event.occurred_at_ms < seg_end) {
          has_content = true;
          break;
        }
      }
      if (!has_content) {
        for (const loom::task::Task& task : tasks_) {
          if ((task.created_at_ms >= seg_start &&
               task.created_at_ms < seg_end) ||
              (task.updated_at_ms >= seg_start &&
               task.updated_at_ms < seg_end)) {
            has_content = true;
            break;
          }
        }
      }
      if (!has_content) {
        for (const Span& span : spans) {
          const double sx0 = norm_to_px(span.x0);
          const double sx1 = norm_to_px(span.x1);
          const double seg_x0 = norm_to_px(
              static_cast<double>(seg_start - view_left) /
              static_cast<double>(timeline_.window_ms));
          const double seg_x1 = norm_to_px(
              static_cast<double>(seg_end - view_left) /
              static_cast<double>(timeline_.window_ms));
          if (sx1 >= seg_x0 && sx0 <= seg_x1) {
            has_content = true;
            break;
          }
        }
      }
      const int64_t tick_ms = seg_start + (seg_end - seg_start) / 2;
      std::string tick_text;
      if (has_content) {
        tick_text = format_clock_ms(tick_ms, false);
      } else if (timeline_.window_ms <= kDayMs) {
        tick_text = format_timeline_day(tick_ms, "week");
      } else if (timeline_.window_ms <= 31 * kDayMs) {
        tick_text = format_timeline_day(tick_ms, "date");
      } else {
        tick_text = format_timeline_day(tick_ms, "month");
      }
      draw_text(x0 + (x1 - x0) * (index + 0.5) / 5.0, surface_h - 2.0,
                tick_text, 0.6, 0.7, 0.85, 0.75, 2);
    }

    const double zoom_ratio =
        static_cast<double>(kTimelineDefaultWindowMs) /
        static_cast<double>(std::max<int64_t>(1, timeline_.window_ms));
    const std::string summary =
        "事件 " + std::to_string(events.size()) + " · 任务 " +
        std::to_string(tasks_.size()) + " · 应用 " +
        std::to_string(app_tracks.size()) + " · 范围 " +
        format_clock_ms(view_left, false) + "-" +
        format_clock_ms(view_left + timeline_.window_ms, false) + " · 缩放 " +
        std::to_string(zoom_ratio).substr(0, 4) + "x";
    draw_text(margin, margin + 2.0, summary, 0.7, 0.8, 0.95, 0.85, 0);

    const int stride = cairo_image_surface_get_stride(surface);
    const uint8_t* source = cairo_image_surface_get_data(surface);
    std::vector<uint8_t> rgba(static_cast<std::size_t>(surface_w) * surface_h * 4);
    for (int row = 0; row < surface_h; ++row) {
      std::memcpy(rgba.data() + static_cast<std::size_t>(row) * surface_w * 4,
                  source + static_cast<std::size_t>(row) * stride,
                  static_cast<std::size_t>(surface_w) * 4);
    }
    panel.renderer->set_timeline_surface(rgba.data(), surface_w, surface_h);
    pango_font_description_free(desc);
    g_object_unref(layout);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
  }

  timeline_.events = std::move(events);
  update_timeline_hud();
}


// ===== BLOCK2 =====

std::vector<LoomDesktop::TimelineTrack> LoomDesktop::timeline_tracks() const {
  std::vector<TimelineTrack> tracks;
  TimelineTrack main_track;
  main_track.track_id = "main";
  main_track.label = "主时间线";
  main_track.type = "main";
  main_track.order = 0;
  tracks.push_back(main_track);
  int order = 1;
  for (const AppRun& run : app_runs_) {
    bool found = false;
    for (const TimelineTrack& track : tracks) {
      if (track.track_id == run.label) {
        found = true;
        break;
      }
    }
    if (found) {
      continue;
    }
    TimelineTrack track;
    track.track_id = run.label;
    track.label = run.label;
    track.type = "app";
    track.order = order++;
    tracks.push_back(track);
  }
  return tracks;
}

std::vector<LoomDesktop::TimelineInterval> LoomDesktop::timeline_intervals()
    const {
  std::vector<TimelineInterval> intervals;
  // Application activity intervals: one per launch, projected from the real
  // lifecycle records (never merged by application name).
  for (const AppRun& run : app_runs_) {
    TimelineInterval interval;
    interval.interval_id = run.activity_id;
    interval.track_id = run.label;
    interval.activity_id = run.activity_id;
    interval.label = run.label;
    interval.start_ms = run.start_ms;
    interval.end_ms = run.end_ms;
    interval.status = run.status;
    interval.source_type = "app";
    intervals.push_back(interval);
  }
  // Task intervals follow their real created/updated timestamps.
  if (task_store_ != nullptr) {
    const std::vector<loom::task::Task> tasks = task_store_->load_all();
    for (const loom::task::Task& task : tasks) {
      TimelineInterval interval;
      interval.interval_id = "task-" + task.task_id;
      interval.track_id = "main";
      interval.object_id = task.task_id;
      interval.label = task.description;
      interval.start_ms = task.created_at_ms;
      interval.end_ms = task.updated_at_ms;
      interval.status = loom::task::to_string(task.state);
      interval.source_type = "task";
      intervals.push_back(interval);
    }
  }
  return intervals;
}

LoomDesktop::TimelineViewport LoomDesktop::timeline_viewport() const {
  TimelineViewport viewport;
  viewport.start_ms = timeline_.center_ms - timeline_.window_ms / 2;
  viewport.end_ms = timeline_.center_ms + timeline_.window_ms / 2;
  viewport.zoom = static_cast<double>(kTimelineDefaultWindowMs) /
                  static_cast<double>(std::max<int64_t>(1, timeline_.window_ms));
  viewport.offset_ms = timeline_.center_ms;
  return viewport;
}

}  // namespace loom::desktop
