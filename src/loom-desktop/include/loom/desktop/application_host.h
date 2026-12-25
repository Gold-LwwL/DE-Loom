#pragma once

#include "loom/desktop/window_manager.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <sys/types.h>

namespace loom::integration {
class ApplicationRegistry;
}

namespace loom::desktop {

enum class ApplicationHostState {
  Created,
  Starting,
  Running,
  Embedded,
  Hidden,
  Stopping,
  Stopped,
  Failed,
};

struct ApplicationInstance {
  std::string application_id;
  pid_t pid = 0;
  Window window = None;
  ApplicationHostState state = ApplicationHostState::Created;
  bool embedded = false;
  bool hidden = false;
  std::string title;
  std::string wm_class;
};

class ApplicationHost {
 public:
  ApplicationHost(x11::DisplayConnection& display, WindowManager& window_manager,
                  loom::integration::ApplicationRegistry* registry = nullptr);

  bool attach(const std::string& application_id, pid_t pid, Window window);
  bool detach(const std::string& application_id);
  bool activate(const std::string& application_id);
  bool deactivate(const std::string& application_id);
  bool hide(const std::string& application_id, bool hidden);
  bool close(const std::string& application_id);
  bool resize(const std::string& application_id, int width, int height);
  bool move_resize(const std::string& application_id, int x, int y, int width,
                   int height);
  bool remove(const std::string& application_id);

  const ApplicationInstance* find(const std::string& application_id) const;
  ApplicationInstance* find(const std::string& application_id);
  std::vector<std::string> applications() const;
  std::string active() const { return active_; }
  std::size_t count() const { return instances_.size(); }

 private:
  void update_registry(const ApplicationInstance& instance,
                       const std::string& reason);

  x11::DisplayConnection& display_;
  WindowManager& window_manager_;
  loom::integration::ApplicationRegistry* registry_ = nullptr;
  std::map<std::string, ApplicationInstance> instances_;
  std::string active_;
};

}  // namespace loom::desktop
