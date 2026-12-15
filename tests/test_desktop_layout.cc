// P0-F tests for the desktop layout model and layout engine (P0-B):
// - layout computed from the actual available window size (no fixed pixel
//   coords),
// - central region automatically takes the remaining space,
// - region size adjustment with minimum size limits,
// - collapse/expand,
// - profile save/load,
// - geometry stays within main window bounds across multiple resolutions.

#include "loom/graphics/layout.h"

#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace loom::graphics;

bool in_bounds(const RegionRect& rect, int w, int h) {
  return rect.x >= 0 && rect.y >= 0 &&
         rect.x + rect.w <= w && rect.y + rect.h <= h;
}

bool regions_within_bounds(const LayoutEngine& engine, int w, int h) {
  for (const RegionRect& rect : engine.rects()) {
    if (!in_bounds(rect, w, h)) {
      return false;
    }
  }
  return true;
}

// The fixed profile sizes only hold when the window is large enough to fit
// the full layout (P0-B); smaller windows clamp edge sizes to the available
// space so regions stay inside the window bounds.
bool fits_profile(int w, int h) {
  return w >= 440 && h >= 230;
}

// Checks the structural invariants for one given window size.
bool check_layout_invariants(const LayoutEngine& engine, int w, int h,
                              bool& problems) {
  problems = false;
  const RegionRect* top = engine.find("top");
  const RegionRect* left = engine.find("left");
  const RegionRect* center = engine.find("center");
  const RegionRect* right = engine.find("right");
  const RegionRect* bottom = engine.find("bottom");
  if (top == nullptr || left == nullptr || center == nullptr ||
      right == nullptr || bottom == nullptr) {
    problems = true;
    return false;
  }
  const bool profile_fits = fits_profile(w, h);
  if (profile_fits) {
    if (top->h != 30 || left->w != 160 || right->w != 280 || bottom->h != 200) {
      problems = true;
      return false;
    }
  }
  // Central region takes the remaining space (P0-B requirement 6).
  if (center->x != left->w || center->y != top->h) {
    problems = true;
    return false;
  }
  if (center->w != w - left->w - right->w ||
      center->h != h - top->h - bottom->h) {
    problems = true;
    return false;
  }
  // All regions stay inside the main window bounds (P0-B requirement 7).
  if (!regions_within_bounds(engine, w, h)) {
    problems = true;
    return false;
  }
  return true;
}

// adjust the named region and verify the computed rect updated.
void ok_check(LayoutEngine& engine, int size, const std::string& name,
              bool& ok) {
  if (!engine.adjust_region(name, size)) {
    std::printf("test_layout_min_size_and_adjust: adjust %s failed\n",
                name.c_str());
    ok = false;
  }
}


int test_layout_multiple_resolutions() {
  const std::vector<std::pair<int, int>> resolutions = {
      {640, 480}, {800, 600}, {1024, 768}, {1280, 720}, {1600, 900},
      {1920, 1080}, {100, 100}, {400, 200}};
  bool ok = true;
  for (const auto& [w, h] : resolutions) {
    LayoutEngine engine = LayoutEngine::default_profile();
    engine.resize(w, h);
    bool problems = false;
    ok = ok && check_layout_invariants(engine, w, h, problems) && !problems;
  }
  std::printf("test_layout_multiple_resolutions (%zu sizes): %s\n",
              resolutions.size(), ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_layout_min_size_and_adjust() {
  LayoutEngine engine = LayoutEngine::default_profile();
  engine.resize(1280, 800);
  bool ok = true;

  // Minimum size limits (P0-B requirement 5): regions cannot shrink below
  // their configured minimum thickness.
  ok_check(engine, -50, "left", ok);  // < min 64 -> clamped to 64
  ok_check(engine, 10, "right", ok);  // < min 120 -> clamped to 120
  ok_check(engine, -10, "bottom", ok);  // < min 120 -> clamped to 120
  const RegionRect* left = engine.find("left");
  const RegionRect* right = engine.find("right");
  const RegionRect* bottom = engine.find("bottom");
  if (left == nullptr || right == nullptr || bottom == nullptr) {
    std::printf("test_layout_min_size_and_adjust: region missing\n");
    return 1;
  }
  if (left->w != 64 || right->w != 120 || bottom->h != 120) {
    std::printf("test_layout_min_size_and_adjust: min-size clamp failed\n");
    return 1;
  }

  // Positive adjustment within the min still applies.
  ok_check(engine, 200, "left", ok);
  if (left->w != 200) {
    std::printf("test_layout_min_size_and_adjust: positive adjust failed\n");
    return 1;
  }

  std::printf("test_layout_min_size_and_adjust: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_layout_collapse_and_restore() {
  LayoutEngine engine = LayoutEngine::default_profile();
  engine.resize(1280, 800);

  bool ok = true;
  // Collapse the left navigation region and verify it takes no space.
  ok = ok && engine.collapse_region("left");
  const RegionRect* nav = engine.find("left");
  if (nav == nullptr || !nav->collapsed || nav->visible || nav->h != 0) {
    std::printf("test_layout_collapse_and_restore: collapse failed\n");
    ok = false;
  }
  ok = ok && engine.restore_region("left");
  const RegionRect* nav2 = engine.find("left");
  if (nav2 == nullptr || nav2->collapsed || !nav2->visible) {
    std::printf("test_layout_collapse_and_restore: restore failed\n");
    ok = false;
  }

  std::printf("test_layout_collapse_and_restore: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int test_layout_profile_roundtrip() {
  const std::string path = "/tmp/loom-phase1-layout-profile.txt";
  LayoutEngine engine = LayoutEngine::default_profile();
  engine.resize(1024, 768);
  const int before_left_w = engine.find("left")->w;
  bool ok = true;
  ok = ok && engine.save_profile(path);
  if (!std::filesystem::exists(path)) {
    std::printf("test_layout_profile_roundtrip: profile file missing\n");
    return 1;
  }
  LayoutEngine loaded = LayoutEngine::default_profile();
  loaded.resize(1024, 768);
  ok = ok && loaded.load_profile(path);
  const RegionRect* loaded_left = loaded.find("left");
  if (loaded_left == nullptr || loaded_left->w != before_left_w) {
    std::printf("test_layout_profile_roundtrip: profile round-trip failed\n");
    return 1;
  }
  std::printf("test_layout_profile_roundtrip: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

}  // namespace

int main() {
  int rc = 0;
  rc |= test_layout_multiple_resolutions();
  rc |= test_layout_min_size_and_adjust();
  rc |= test_layout_collapse_and_restore();
  rc |= test_layout_profile_roundtrip();
  std::printf("test_desktop_layout: %s\n",
              rc == 0 ? "PASS" : "FAIL");
  return rc;
}
