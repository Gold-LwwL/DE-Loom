#include "loom/graphics/monitors.h"

#include "loom/x11/display.h"

#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>

#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace loom::graphics {

Monitors::Monitors(loom::x11::DisplayConnection& display) : display_(&display) {}

Monitors::ScanResult Monitors::scan() {
  ScanResult result;
  result.outputs.clear();

  Display* dpy = display_->display();
  Window root = DefaultRootWindow(dpy);
  XRRScreenResources* res = XRRGetScreenResourcesCurrent(dpy, root);
  if (res == nullptr) {
    return result;
  }

  const RROutput primary = XRRGetOutputPrimary(dpy, root);
  for (int i = 0; i < res->noutput; ++i) {
    XRROutputInfo* output = XRRGetOutputInfo(dpy, res, res->outputs[i]);
    if (output == nullptr) {
      continue;
    }
    if (output->connection != RR_Connected || output->crtc == None) {
      XRRFreeOutputInfo(output);
      continue;
    }
    XRRCrtcInfo* crtc = XRRGetCrtcInfo(dpy, res, output->crtc);
    if (crtc == nullptr) {
      XRRFreeOutputInfo(output);
      continue;
    }
    if (crtc->width < 100 || crtc->height < 100) {
      XRRFreeCrtcInfo(crtc);
      XRRFreeOutputInfo(output);
      continue;
    }

    MonitorInfo info;
    info.name = output->name != nullptr ? output->name : ("output-" + std::to_string(i));
    info.x = crtc->x;
    info.y = crtc->y;
    info.w = static_cast<int>(crtc->width);
    info.h = static_cast<int>(crtc->height);
    info.primary = (res->outputs[i] == primary);

    // Refresh rate from the active mode: rate = dotClock / (hTotal*vTotal).
    for (int m = 0; m < res->nmode; ++m) {
      if (res->modes[m].id == crtc->mode) {
        const XRRModeInfo& mode = res->modes[m];
        if (mode.hTotal > 0 && mode.vTotal > 0) {
          info.refresh_hz = static_cast<int>(
              static_cast<double>(mode.dotClock) /
              (static_cast<double>(mode.hTotal) * mode.vTotal) + 0.5);
        }
        break;
      }
    }
    result.outputs.push_back(info);
    XRRFreeCrtcInfo(crtc);
    XRRFreeOutputInfo(output);
    // Enumerate all connected outputs so master/slave role selection and
    // hotplug added/removed detection work with more than one monitor.
  }
  XRRFreeScreenResources(res);

  result.added = detect_added(result.outputs);
  result.removed = detect_removed(result.outputs, last_names_);
  {
    std::string joined;
    for (const auto& name : names_of(result.outputs)) {
      joined += name;
      joined += " ";
    }
    last_names_ = joined;
  }
  return result;
}

std::vector<std::string> Monitors::names_of(const std::vector<MonitorInfo>& outputs) {
  std::vector<std::string> names;
  for (const auto& info : outputs) {
    names.push_back(info.name);
  }
  return names;
}

namespace {
std::unordered_set<std::string> to_set(const std::vector<std::string>& values) {
  return std::unordered_set<std::string>(values.begin(), values.end());
}

std::unordered_set<std::string> to_set(const std::string& space_separated) {
  std::unordered_set<std::string> set;
  std::istringstream iss(space_separated);
  std::string name;
  while (iss >> name) {
    set.insert(name);
  }
  return set;
}
}  // namespace

std::vector<std::string> Monitors::detect_added(const std::vector<MonitorInfo>& outputs) {
  const std::unordered_set<std::string> current = to_set(names_of(outputs));
  const std::unordered_set<std::string> previous = to_set(last_names_);
  std::vector<std::string> added;
  for (const auto& name : current) {
    if (!previous.count(name)) {
      added.push_back(name);
    }
  }
  return added;
}

std::vector<std::string> Monitors::detect_removed(const std::vector<MonitorInfo>& outputs,
                                                   const std::string& prev_names) {
  const std::unordered_set<std::string> current = to_set(names_of(outputs));
  const std::unordered_set<std::string> previous = to_set(prev_names);
  std::vector<std::string> removed;
  for (const auto& name : previous) {
    if (!current.count(name)) {
      removed.push_back(name);
    }
  }
  return removed;
}

}  // namespace loom::graphics