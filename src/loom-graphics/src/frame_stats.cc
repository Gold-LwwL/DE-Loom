#include "loom/graphics/frame_stats.h"

#include <chrono>
#include <cstdio>

namespace loom::graphics {

namespace {
// Target frame interval in microseconds for the supported refresh rates
// (60Hz baseline; other rates scale by detected display refresh).
constexpr int64_t kTargetFrameUs = 16666;
}  // namespace

void FrameStats::reset() {
  std::lock_guard<std::mutex> lock(mutex_);
  sum_us_ = 0;
  frames_ = 0;
  dropped_frames_ = 0;
  last_frame_us_ = 0;
}

void FrameStats::record_frame(int64_t duration_us) {
  std::lock_guard<std::mutex> lock(mutex_);
  ++frames_;
  sum_us_ += duration_us;
  if (last_frame_us_ != 0) {
    const int64_t delta = duration_us - last_frame_us_;
    if (delta > kTargetFrameUs) {
      // Frames beyond the target interval estimate as dropped frames.
      dropped_frames_ += static_cast<uint64_t>((delta - kTargetFrameUs) / kTargetFrameUs);
    }
  }
  last_frame_us_ = duration_us;
}

int64_t FrameStats::avg_frame_time_us() const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (frames_ == 0) {
    return 0;
  }
  return sum_us_ / static_cast<int64_t>(frames_);
}

double FrameStats::avg_fps() const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (frames_ == 0) {
    return 0.0;
  }
  const int64_t avg = sum_us_ / static_cast<int64_t>(frames_);
  if (avg <= 0) {
    return 0.0;
  }
  return static_cast<double>(kTargetFrameUs) / avg;
}

std::string FrameStats::summary() const {
  std::lock_guard<std::mutex> lock(mutex_);
  char buf[192];
  const int64_t avg = frames_ == 0 ? 0 : sum_us_ / static_cast<int64_t>(frames_);
  const double fps = avg > 0 ? static_cast<double>(kTargetFrameUs) / avg : 0.0;
  std::snprintf(buf, sizeof(buf),
                "frames=%llu avg_frame=%lldus fps~=%.2f dropped~=%llu",
                static_cast<unsigned long long>(frames_),
                static_cast<long long>(avg),
                fps,
                static_cast<unsigned long long>(dropped_frames_));
  return std::string(buf);
}

}  // namespace loom::graphics
