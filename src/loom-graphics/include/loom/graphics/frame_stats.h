#pragma once

#include <cstdint>
#include <mutex>
#include <string>

namespace loom::graphics {

// Frame timing and dropped-frame statistics (docs/04 渲染与帧同步).
// The renderer calls record_frame() after each completed frame; the stats
// expose average frame time and an estimated dropped-frame count.
class FrameStats {
 public:
  // Records a completed frame's duration in microseconds.
  void record_frame(int64_t duration_us);

  int64_t avg_frame_time_us() const;
  double avg_fps() const;
  uint64_t frames() const { return frames_; }

  // Estimated dropped frames between consecutive frame records.
  uint64_t dropped_frames() const { return dropped_frames_; }

  void reset();

  // Renders current stats as one diagnostic line (no secrets).
  std::string summary() const;

 private:
  mutable std::mutex mutex_;
  int64_t sum_us_ = 0;
  uint64_t frames_ = 0;
  uint64_t dropped_frames_ = 0;
  int64_t last_frame_us_ = 0;
};

}  // namespace loom::graphics
