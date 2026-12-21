#pragma once

// Shared constants and helpers for the timeline surface. Kept in a small
// internal header so desktop.cc and desktop_timeline.cc can both use them
// without duplicating definitions.

#include <cstdint>
#include <string>

namespace loom::desktop {

inline constexpr int kTimelineIndex = 4;
inline constexpr int64_t kTimelineMinWindowMs = 5 * 1000;
inline constexpr int64_t kTimelineMaxWindowMs = 24 * 60 * 60 * 1000;
inline constexpr int64_t kTimelineDefaultWindowMs = 10 * 60 * 1000;

namespace timeline_detail {

// Epoch milliseconds -> local wall-clock text for the timeline surface.
std::string format_clock_ms(int64_t timestamp_ms, bool with_seconds);

// Date granularity used by empty timeline divisions: week / day / month /
// full date, so the axis always distinguishes year-month-day.
std::string format_timeline_day(int64_t timestamp_ms, const char* style);

}  // namespace timeline_detail

}  // namespace loom::desktop
