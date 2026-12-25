#include "loom/desktop/application_host.h"

#include "loom/integration/application_registry.h"

#include <algorithm>
#include <utility>

namespace loom::desktop {

namespace {

const char* state_name(ApplicationHostState state) {
  switch (state) {
    case ApplicationHostState::Created: return "Created";
    case ApplicationHostState::Starting: return "Starting";
    case ApplicationHostState::Running: return "Running";
    case ApplicationHostState::Embedded: return "Embedded";
    case ApplicationHostState::Hidden: return "Hidden";
    case ApplicationHostState::Stopping: return "Stopping";
    case ApplicationHostState::Stopped: return "Stopped";
    case ApplicationHostState::Failed: return "Failed";
  }
  return "Unknown";
}

loom::integration::ApplicationState to_registry_state(
    ApplicationHostState state) {
  switch (state) {
    case ApplicationHostState::Created:
    case ApplicationHostState::Starting:
      return loom::integration::ApplicationState::Starting;
    case ApplicationHostState::Running:
    case ApplicationHostState::Embedded:
      return loom::integration::ApplicationState::Running;
    case ApplicationHostState::Hidden:
      return loom::integration::ApplicationState::Minimized;
    case ApplicationHostState::Stopping:
      return loom::integration::ApplicationState::Stopping;
    case ApplicationHostState::Stopped:
      return loom::integration::ApplicationState::Stopped;
    case ApplicationHostState::Failed:
      return loom::integration::ApplicationState::Crashed;
  }
  return loom::integration::ApplicationState::Unknown;
}

}  // namespace

ApplicationHost::ApplicationHost(x11::DisplayConnection& display,
                                 WindowManager& window_manager,
                                 loom::integration::ApplicationRegistry* registry)
    : display_(display), window_manager_(window_manager), registry_(registry) {}

bool ApplicationHost::attach(const std::string& application_id, pid_t pid,
                             Window window) {
  if (application_id.empty() || window == None) {
    return false;
  }
  ApplicationInstance& instance = instances_[application_id];
  instance.application_id = application_id;
  instance.pid = pid;
  instance.window = window;
  instance.state = ApplicationHostState::Running;
  instance.hidden = false;
  if (window_manager_.manage_window(window)) {
    window_manager_.set_window_pid(window, pid);
    window_manager_.set_window_title(window, application_id);
    if (window_manager_.embed_window(window)) {
      instance.embedded = true;
      instance.state = ApplicationHostState::Embedded;
    }
  }
  active_ = application_id;
  update_registry(instance, "attached");
  return true;
}

bool ApplicationHost::detach(const std::string& application_id) {
  ApplicationInstance* instance = find(application_id);
  if (instance == nullptr) {
    return false;
  }
  if (instance->embedded) {
    window_manager_.detach_window(instance->window);
    instance->embedded = false;
  }
  instance->state = ApplicationHostState::Running;
  if (active_ == application_id) {
    active_.clear();
  }
  update_registry(*instance, "detached");
  return true;
}

bool ApplicationHost::activate(const std::string& application_id) {
  ApplicationInstance* instance = find(application_id);
  if (instance == nullptr) {
    return false;
  }
  for (auto& entry : instances_) {
    if (entry.first != application_id && entry.second.state ==
                                              ApplicationHostState::Embedded) {
      window_manager_.hide_window(entry.second.window);
      entry.second.hidden = true;
      entry.second.state = ApplicationHostState::Hidden;
      update_registry(entry.second, "deactivated");
    }
  }
  if (instance->hidden || instance->state == ApplicationHostState::Hidden) {
    window_manager_.restore_window(instance->window);
    instance->hidden = false;
    instance->state = instance->embedded ? ApplicationHostState::Embedded
                                         : ApplicationHostState::Running;
  }
  window_manager_.activate_window(instance->window);
  active_ = application_id;
  update_registry(*instance, "activated");
  return true;
}

bool ApplicationHost::deactivate(const std::string& application_id) {
  ApplicationInstance* instance = find(application_id);
  if (instance == nullptr) {
    return false;
  }
  window_manager_.deactivate_window(instance->window);
  if (active_ == application_id) {
    active_.clear();
  }
  update_registry(*instance, "deactivated");
  return true;
}

bool ApplicationHost::hide(const std::string& application_id, bool hidden) {
  ApplicationInstance* instance = find(application_id);
  if (instance == nullptr) {
    return false;
  }
  if (hidden) {
    window_manager_.hide_window(instance->window);
    instance->hidden = true;
    instance->state = ApplicationHostState::Hidden;
  } else {
    window_manager_.restore_window(instance->window);
    instance->hidden = false;
    instance->state = instance->embedded ? ApplicationHostState::Embedded
                                         : ApplicationHostState::Running;
  }
  if (active_ == application_id && hidden) {
    active_.clear();
  }
  update_registry(*instance, hidden ? "hidden" : "restored");
  return true;
}

bool ApplicationHost::close(const std::string& application_id) {
  ApplicationInstance* instance = find(application_id);
  if (instance == nullptr) {
    return false;
  }
  instance->state = ApplicationHostState::Stopping;
  update_registry(*instance, "closing");
  const bool sent = window_manager_.send_delete(instance->window);
  if (!sent) {
    window_manager_.hide_window(instance->window);
  }
  return sent;
}

bool ApplicationHost::resize(const std::string& application_id, int width,
                             int height) {
  ApplicationInstance* instance = find(application_id);
  if (instance == nullptr) {
    return false;
  }
  return window_manager_.resize_window(instance->window, width, height);
}

bool ApplicationHost::move_resize(const std::string& application_id, int x,
                                  int y, int width, int height) {
  ApplicationInstance* instance = find(application_id);
  if (instance == nullptr) {
    return false;
  }
  return window_manager_.move_resize_window(instance->window, x, y, width,
                                            height);
}

bool ApplicationHost::remove(const std::string& application_id) {
  ApplicationInstance* instance = find(application_id);
  if (instance == nullptr) {
    return false;
  }
  if (instance->embedded) {
    window_manager_.detach_window(instance->window);
  }
  window_manager_.unmanage_window(instance->window);
  instances_.erase(application_id);
  if (active_ == application_id) {
    active_.clear();
  }
  return true;
}

const ApplicationInstance* ApplicationHost::find(
    const std::string& application_id) const {
  const auto it = instances_.find(application_id);
  return it == instances_.end() ? nullptr : &it->second;
}

ApplicationInstance* ApplicationHost::find(const std::string& application_id) {
  const auto it = instances_.find(application_id);
  return it == instances_.end() ? nullptr : &it->second;
}

std::vector<std::string> ApplicationHost::applications() const {
  std::vector<std::string> result;
  result.reserve(instances_.size());
  for (const auto& entry : instances_) {
    result.push_back(entry.first);
  }
  return result;
}

void ApplicationHost::update_registry(const ApplicationInstance& instance,
                                      const std::string& reason) {
  if (registry_ == nullptr) {
    return;
  }
  registry_->update_state(instance.application_id,
                          to_registry_state(instance.state), reason);
}

}  // namespace loom::desktop
