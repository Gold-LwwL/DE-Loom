#include "loom/desktop/window_manager.h"

#include "loom/x11/wm.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace loom::desktop {

namespace {

constexpr long kNormalState = 1;
constexpr long kIconicState = 3;

std::string atom_name(Display* display, Atom atom) {
  if (atom == None) {
    return {};
  }
  char* name = XGetAtomName(display, atom);
  if (name == nullptr) {
    return {};
  }
  std::string result(name);
  XFree(name);
  return result;
}

std::string read_string_property(Display* display, Window window,
                                 const char* property_name) {
  const Atom property = XInternAtom(display, property_name, False);
  if (property == None) {
    return {};
  }
  Atom actual_type = None;
  int actual_format = 0;
  unsigned long item_count = 0;
  unsigned long bytes_after = 0;
  unsigned char* data = nullptr;
  if (XGetWindowProperty(display, window, property, 0, 4096, False,
                         AnyPropertyType, &actual_type, &actual_format,
                         &item_count, &bytes_after, &data) != Success ||
      data == nullptr) {
    return {};
  }
  std::string value(reinterpret_cast<char*>(data), item_count);
  XFree(data);
  return value;
}

bool read_window_property(Display* display, Window window,
                          const char* property_name, Window* value) {
  const Atom property = XInternAtom(display, property_name, False);
  if (property == None || value == nullptr) {
    return false;
  }
  Atom actual_type = None;
  int actual_format = 0;
  unsigned long item_count = 0;
  unsigned long bytes_after = 0;
  unsigned char* data = nullptr;
  if (XGetWindowProperty(display, window, property, 0, 1, False, XA_WINDOW,
                         &actual_type, &actual_format, &item_count,
                         &bytes_after, &data) != Success ||
      data == nullptr || actual_format != 32 || item_count != 1) {
    if (data != nullptr) {
      XFree(data);
    }
    return false;
  }
  *value = reinterpret_cast<Window*>(data)[0];
  XFree(data);
  return *value != None;
}

bool read_cardinal_property(Display* display, Window window,
                            const char* property_name, unsigned long* value) {
  const Atom property = XInternAtom(display, property_name, False);
  if (property == None || value == nullptr) {
    return false;
  }
  Atom actual_type = None;
  int actual_format = 0;
  unsigned long item_count = 0;
  unsigned long bytes_after = 0;
  unsigned char* data = nullptr;
  if (XGetWindowProperty(display, window, property, 0, 1, False, XA_CARDINAL,
                         &actual_type, &actual_format, &item_count,
                         &bytes_after, &data) != Success ||
      data == nullptr || actual_format != 32 || item_count != 1) {
    if (data != nullptr) {
      XFree(data);
    }
    return false;
  }
  *value = reinterpret_cast<unsigned long*>(data)[0];
  XFree(data);
  return true;
}

bool read_atom_list_property(Display* display, Window window,
                             const char* property_name,
                             std::vector<Atom>* values) {
  const Atom property = XInternAtom(display, property_name, False);
  if (property == None || values == nullptr) {
    return false;
  }
  Atom actual_type = None;
  int actual_format = 0;
  unsigned long item_count = 0;
  unsigned long bytes_after = 0;
  unsigned char* data = nullptr;
  if (XGetWindowProperty(display, window, property, 0, 1024, False, XA_ATOM,
                         &actual_type, &actual_format, &item_count,
                         &bytes_after, &data) != Success ||
      data == nullptr || actual_format != 32) {
    if (data != nullptr) {
      XFree(data);
    }
    return false;
  }
  const Atom* atoms = reinterpret_cast<Atom*>(data);
  values->assign(atoms, atoms + item_count);
  XFree(data);
  return true;
}

WindowType window_type_from_atoms(Display* display,
                                  const std::vector<Atom>& atoms) {
  for (Atom atom : atoms) {
    const std::string name = atom_name(display, atom);
    if (name == "_NET_WM_WINDOW_TYPE_DIALOG") return WindowType::Dialog;
    if (name == "_NET_WM_WINDOW_TYPE_UTILITY") return WindowType::Utility;
    if (name == "_NET_WM_WINDOW_TYPE_TOOLBAR") return WindowType::Toolbar;
    if (name == "_NET_WM_WINDOW_TYPE_MENU") return WindowType::Menu;
    if (name == "_NET_WM_WINDOW_TYPE_POPUP_MENU") {
      return WindowType::PopupMenu;
    }
    if (name == "_NET_WM_WINDOW_TYPE_DROPDOWN_MENU") {
      return WindowType::DropdownMenu;
    }
    if (name == "_NET_WM_WINDOW_TYPE_TOOLTIP") return WindowType::Tooltip;
    if (name == "_NET_WM_WINDOW_TYPE_SPLASH") return WindowType::Splash;
    if (name == "_NET_WM_WINDOW_TYPE_DOCK") return WindowType::Dock;
    if (name == "_NET_WM_WINDOW_TYPE_DESKTOP") return WindowType::Desktop;
    if (name == "_NET_WM_WINDOW_TYPE_NORMAL") return WindowType::Normal;
  }
  return atoms.empty() ? WindowType::Unknown : WindowType::Unknown;
}

bool is_manageable_type(WindowType type) {
  return type == WindowType::Normal || type == WindowType::Dialog ||
         type == WindowType::Utility || type == WindowType::Toolbar ||
         type == WindowType::Splash || type == WindowType::Unknown;
}

bool is_embedded_type(WindowType type) {
  return type == WindowType::Normal || type == WindowType::Unknown;
}

bool window_exists(Display* display, Window window) {
  XWindowAttributes attributes{};
  return window != None && XGetWindowAttributes(display, window, &attributes);
}

Window parent_of(Display* display, Window window) {
  Window root = None;
  Window parent = None;
  Window* children = nullptr;
  unsigned int child_count = 0;
  if (window == None ||
      XQueryTree(display, window, &root, &parent, &children, &child_count) == 0) {
    return None;
  }
  if (children != nullptr) {
    XFree(children);
  }
  return parent;
}

void set_cardinal(Display* display, Window window, const char* property_name,
                  long value) {
  const Atom property = XInternAtom(display, property_name, False);
  if (property != None) {
    const unsigned long item = static_cast<unsigned long>(value);
    XChangeProperty(display, window, property, XA_CARDINAL, 32,
                    PropModeReplace, reinterpret_cast<const unsigned char*>(&item),
                    1);
  }
}

void set_window_property(Display* display, Window window,
                         const char* property_name, Window value) {
  const Atom property = XInternAtom(display, property_name, False);
  if (property != None) {
    XChangeProperty(display, window, property, XA_WINDOW, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&value), 1);
  }
}

void set_atom_list(Display* display, Window window, const char* property_name,
                   const std::vector<Atom>& values) {
  const Atom property = XInternAtom(display, property_name, False);
  if (property != None) {
    XChangeProperty(display, window, property, XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(values.data()),
                    static_cast<int>(values.size()));
  }
}

void set_window_list(Display* display, Window window,
                    const char* property_name,
                    const std::vector<Window>& values) {
  const Atom property = XInternAtom(display, property_name, False);
  if (property != None) {
    XChangeProperty(display, window, property, XA_WINDOW, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(values.data()),
                    static_cast<int>(values.size()));
  }
}

void set_text_property(Display* display, Window window, const char* property_name,
                       const std::string& value, Atom type) {
  const Atom property = XInternAtom(display, property_name, False);
  if (property != None) {
    XChangeProperty(display, window, property, type, 8, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(value.data()),
                    static_cast<int>(value.size()));
  }
}

void send_client_message(Display* display, Window destination, Window window,
                         Atom message_type, long data0 = 0, long data1 = 0,
                         long data2 = 0, long data3 = 0, long data4 = 0) {
  XEvent event{};
  event.xclient.type = ClientMessage;
  event.xclient.window = window;
  event.xclient.message_type = message_type;
  event.xclient.format = 32;
  event.xclient.data.l[0] = data0;
  event.xclient.data.l[1] = data1;
  event.xclient.data.l[2] = data2;
  event.xclient.data.l[3] = data3;
  event.xclient.data.l[4] = data4;
  XSendEvent(display, destination, False, NoEventMask, &event);
  XFlush(display);
}

}  // namespace

bool WindowRegistry::add(const ManagedWindow& window) {
  if (window.window == None || entries_.find(window.window) != entries_.end()) {
    return false;
  }
  entries_.emplace(window.window, window);
  stack_.push_back(window.window);
  return true;
}

bool WindowRegistry::remove(Window window) {
  if (entries_.erase(window) == 0) {
    return false;
  }
  stack_.erase(std::remove(stack_.begin(), stack_.end(), window),
               stack_.end());
  return true;
}

ManagedWindow* WindowRegistry::find(Window window) {
  const auto it = entries_.find(window);
  return it == entries_.end() ? nullptr : &it->second;
}

const ManagedWindow* WindowRegistry::find(Window window) const {
  const auto it = entries_.find(window);
  return it == entries_.end() ? nullptr : &it->second;
}

bool WindowRegistry::contains(Window window) const {
  return entries_.find(window) != entries_.end();
}

std::vector<const ManagedWindow*> WindowRegistry::all() const {
  std::vector<const ManagedWindow*> result;
  result.reserve(entries_.size());
  for (const auto& entry : entries_) {
    result.push_back(&entry.second);
  }
  return result;
}

std::vector<Window> WindowRegistry::clients() const {
  std::vector<Window> result;
  result.reserve(stack_.size());
  for (Window window : stack_) {
    if (entries_.find(window) != entries_.end()) {
      result.push_back(window);
    }
  }
  return result;
}

std::vector<Window> WindowRegistry::stacking() const {
  return clients();
}

void WindowRegistry::set_stacking(const std::vector<Window>& order) {
  stack_.clear();
  for (Window window : order) {
    if (entries_.find(window) != entries_.end() &&
        std::find(stack_.begin(), stack_.end(), window) == stack_.end()) {
      stack_.push_back(window);
    }
  }
  for (const auto& entry : entries_) {
    if (std::find(stack_.begin(), stack_.end(), entry.first) == stack_.end()) {
      stack_.push_back(entry.first);
    }
  }
}

void WindowRegistry::clear() {
  entries_.clear();
  stack_.clear();
}

std::size_t WindowRegistry::count() const {
  return entries_.size();
}

bool FocusManager::set_active(Window window) {
  if (window == None) {
    return clear();
  }
  active_ = window;
  return true;
}

bool FocusManager::clear() {
  active_ = None;
  return true;
}

WindowManager::WindowManager(x11::DisplayConnection& display, Window main_window)
    : display_(display), main_window_(main_window) {}

WindowManager::~WindowManager() {
  shutdown();
}

bool WindowManager::initialize(std::string* error) {
  if (initialized_) {
    return true;
  }
  Display* display = display_.display();
  screen_ = display_.screen();
  root_ = RootWindow(display, screen_);
  last_error_.clear();

  wm_sn_ = XInternAtom(display,
                       ("WM_S" + std::to_string(screen_)).c_str(), False);
  if (wm_sn_ == None) {
    last_error_ = "failed to intern WM_S" + std::to_string(screen_);
    if (error != nullptr) *error = last_error_;
    return false;
  }

  Window existing_owner = XGetSelectionOwner(display, wm_sn_);
  if (existing_owner != None && existing_owner != main_window_) {
    last_error_ = "another window manager owns WM_S" +
                  std::to_string(screen_) +
                  "; stop the existing window manager or use nested mode";
    if (error != nullptr) *error = last_error_;
    return false;
  }

  XSetWindowAttributes check_attributes{};
  check_attributes.override_redirect = True;
  wm_check_window_ = XCreateWindow(
      display, root_, -100, -100, 1, 1, 0, CopyFromParent, InputOutput,
      CopyFromParent, CWOverrideRedirect, &check_attributes);
  if (wm_check_window_ == None) {
    last_error_ = "failed to create WM check window";
    if (error != nullptr) *error = last_error_;
    return false;
  }

  if (!x11::acquire_substructure_redirect(display_, &last_error_)) {
    if (wm_check_window_ != None) {
      XDestroyWindow(display, wm_check_window_);
      wm_check_window_ = None;
    }
    if (error != nullptr) *error = last_error_;
    return false;
  }
  owns_redirect_ = true;

  XSetSelectionOwner(display, wm_sn_, wm_check_window_, CurrentTime);
  XSync(display, False);
  if (XGetSelectionOwner(display, wm_sn_) != wm_check_window_) {
    last_error_ = "failed to acquire WM_S" + std::to_string(screen_) +
                  " selection";
    x11::release_substructure_redirect(display_);
    owns_redirect_ = false;
    XDestroyWindow(display, wm_check_window_);
    wm_check_window_ = None;
    if (error != nullptr) *error = last_error_;
    return false;
  }
  owns_selection_ = true;

  intern_atoms();
  select_root_events();
  publish_supported_atoms();
  publish_wm_check();
  publish_desktop_state();
  update_ewmh();
  initialized_ = true;
  return true;
}

void WindowManager::shutdown() {
  if (!initialized_ && !owns_selection_ && !owns_redirect_ &&
      wm_check_window_ == None) {
    return;
  }
  restore_windows_on_exit();
  initialized_ = false;
  owns_selection_ = false;
  owns_redirect_ = false;
  wm_check_window_ = None;
  registry_.clear();
  focus_.clear();
  last_error_.clear();
}

bool WindowManager::manage_window(Window client) {
  if (!initialized_ || client == None || client == main_window_ ||
      client == wm_check_window_) {
    return false;
  }
  if (registry_.contains(client)) {
    refresh_managed_window(client);
    return true;
  }
  Display* display = display_.display();
  XWindowAttributes attributes{};
  if (!XGetWindowAttributes(display, client, &attributes)) {
    return false;
  }
  if (attributes.override_redirect) {
    XMapWindow(display, client);
    return true;
  }

  ManagedWindow window;
  window.window = client;
  window.frame = client;
  window.state = WindowState::Managed;
  window.type = WindowType::Unknown;
  window.mapped = attributes.map_state != IsUnmapped;
  window.viewable = attributes.map_state == IsViewable;
  window.x = attributes.x;
  window.y = attributes.y;
  window.width = attributes.width;
  window.height = attributes.height;
  window.border_width = attributes.border_width;
  window.has_saved_geometry = true;
  window.saved_x = attributes.x;
  window.saved_y = attributes.y;
  window.saved_width = attributes.width;
  window.saved_height = attributes.height;
  window.saved_border_width = attributes.border_width;
  if (!registry_.add(window)) {
    return false;
  }
  XAddToSaveSet(display, client);
  refresh_managed_window(client);
  ManagedWindow* managed = registry_.find(client);
  if (managed == nullptr) {
    return false;
  }
  if (managed->override_redirect || !is_manageable_type(managed->type)) {
    XRemoveFromSaveSet(display, client);
    registry_.remove(client);
    XMapWindow(display, client);
    return true;
  }
  if (managed->type == WindowType::Dialog && managed->transient_for != None) {
    position_transient_window(client);
  }
  update_ewmh();
  return true;
}

bool WindowManager::unmanage_window(Window client) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  const Window transient_for = window->transient_for;
  const bool was_active = focus_.is_active(client);
  for (const ManagedWindow* child : registry_.all()) {
    if (child->transient_for == client && window_exists(display_.display(),
                                                        child->window)) {
      send_delete(child->window);
    }
  }
  if (window->embedded) {
    detach_window(client);
  }
  XRemoveFromSaveSet(display_.display(), client);
  registry_.remove(client);
  if (was_active) {
    Window next = None;
    if (transient_for != None && registry_.contains(transient_for)) {
      next = transient_for;
    }
    if (next == None) {
      next = next_focus_candidate();
    }
    if (next != None) {
      activate_window(next);
    } else {
      focus_.clear();
      update_ewmh();
    }
  } else {
    update_ewmh();
  }
  return true;
}

bool WindowManager::embed_window(Window client) {
  if (!initialized_ || host_window_ == None) {
    return false;
  }
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr || !is_embedded_type(window->type) ||
      window->transient_for != None || window->override_redirect) {
    return false;
  }
  if (window->embedded) {
    return move_resize_window(client, 0, 0, window->width, window->height);
  }
  Display* display = display_.display();
  XWindowAttributes attributes{};
  if (!XGetWindowAttributes(display, client, &attributes)) {
    return false;
  }
  window->has_saved_geometry = true;
  window->saved_x = attributes.x;
  window->saved_y = attributes.y;
  window->saved_width = attributes.width;
  window->saved_height = attributes.height;
  window->saved_border_width = attributes.border_width;

  x11::ReparentEngine reparent(display_);
  if (!reparent.attach(host_window_, client, 0, 0, attributes.width,
                       attributes.height)) {
    return false;
  }
  window->embedded = true;
  window->state = WindowState::Embedded;
  window->mapped = true;
  window->viewable = true;
  window->x = 0;
  window->y = 0;
  update_ewmh();
  return true;
}

bool WindowManager::detach_window(Window client) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr || !window->embedded) {
    return false;
  }
  Display* display = display_.display();
  x11::ReparentEngine reparent(display_);
  const bool ok = reparent.detach(client, window->saved_x, window->saved_y,
                                  static_cast<unsigned int>(window->saved_width),
                                  static_cast<unsigned int>(window->saved_height));
  if (!ok) {
    return false;
  }
  window->embedded = false;
  window->state = WindowState::Managed;
  window->x = window->saved_x;
  window->y = window->saved_y;
  window->width = window->saved_width;
  window->height = window->saved_height;
  update_ewmh();
  return true;
}

bool WindowManager::resize_window(Window client, int width, int height) {
  return move_resize_window(client, 0, 0, width, height);
}

bool WindowManager::move_resize_window(Window client, int x, int y, int width,
                                       int height) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr || width <= 0 || height <= 0) {
    return false;
  }
  Display* display = display_.display();
  XWindowChanges changes{};
  long mask = 0;
  if (window->embedded) {
    changes.x = 0;
    changes.y = 0;
    mask |= CWX | CWY;
  } else {
    changes.x = x;
    changes.y = y;
    mask |= CWX | CWY;
  }
  apply_size_hints(*window, changes, &mask);
  changes.width = std::max(1, width);
  changes.height = std::max(1, height);
  mask |= CWWidth | CWHeight;
  if (XConfigureWindow(display, client, mask, &changes) == 0) {
    return false;
  }
  window->x = window->embedded ? 0 : x;
  window->y = window->embedded ? 0 : y;
  window->width = changes.width;
  window->height = changes.height;
  XSync(display, False);
  position_transient_windows(client);
  return true;
}

bool WindowManager::activate_window(Window client) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  if (window->hidden || window->state == WindowState::Hidden ||
      window->state == WindowState::Minimized) {
    restore_window(client);
  }
  Display* display = display_.display();
  if (window->embedded) {
    XRaiseWindow(display, client);
  }
  if (window->input) {
    XSetInputFocus(display, client, RevertToParent, CurrentTime);
  } else if (window->take_focus) {
    send_client_message(display, client, client, wm_protocols_, wm_take_focus_,
                        CurrentTime);
  } else {
    XSetInputFocus(display, main_window_, RevertToParent, CurrentTime);
  }
  focus_.set_active(client);
  raise_transient_windows(client);
  for (const ManagedWindow* child : registry_.all()) {
    if (child->transient_for == client && child->modal && !child->hidden) {
      activate_window(child->window);
      break;
    }
  }
  update_ewmh();
  XSync(display, False);
  return true;
}

bool WindowManager::deactivate_window(Window client) {
  if (!focus_.is_active(client)) {
    return false;
  }
  focus_.clear();
  XSetInputFocus(display_.display(), main_window_, RevertToParent, CurrentTime);
  update_ewmh();
  return true;
}

bool WindowManager::hide_window(Window client) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  set_window_visibility(client, true, true);
  return true;
}

bool WindowManager::minimize_window(Window client) {
  if (!hide_window(client)) {
    return false;
  }
  registry_.find(client)->state = WindowState::Minimized;
  return true;
}

bool WindowManager::restore_window(Window client) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  set_window_visibility(client, false, true);
  return true;
}

bool WindowManager::close_window(Window client) {
  return send_delete(client);
}

bool WindowManager::send_delete(Window client) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  const bool supports_delete =
      std::find(window->protocols.begin(), window->protocols.end(),
                "WM_DELETE_WINDOW") != window->protocols.end();
  if (!supports_delete) {
    return false;
  }
  send_client_message(display_.display(), client, client, wm_protocols_,
                      wm_delete_window_, CurrentTime);
  return true;
}

bool WindowManager::set_active_window(Window client) {
  return activate_window(client);
}

bool WindowManager::set_window_state(Window client, WindowState state) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->state = state;
  if (state == WindowState::Hidden || state == WindowState::Minimized) {
    window->hidden = true;
  }
  update_ewmh();
  return true;
}

bool WindowManager::set_window_embedded(Window client, bool embedded) {
  return embedded ? embed_window(client) : detach_window(client);
}

bool WindowManager::set_window_mapped(Window client, bool mapped) {
  return mapped ? restore_window(client) : hide_window(client);
}

bool WindowManager::set_window_type(Window client, WindowType type) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->type = type;
  if (type == WindowType::Dialog && window->transient_for != None) {
    position_transient_window(client);
  }
  return true;
}

bool WindowManager::set_window_title(Window client, const std::string& title) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->title = title;
  XStoreName(display_.display(), client, title.c_str());
  return true;
}

bool WindowManager::set_window_class(Window client, const std::string& wm_class) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->wm_class = wm_class;
  return true;
}

bool WindowManager::set_window_pid(Window client, pid_t pid) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->pid = pid;
  if (pid > 0) {
    set_cardinal(display_.display(), client, "_NET_WM_PID", pid);
  }
  return true;
}

bool WindowManager::set_window_transient_for(Window client,
                                             Window transient_for) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->transient_for = transient_for;
  if (transient_for != None) {
    XSetTransientForHint(display_.display(), client, transient_for);
  } else {
    XDeleteProperty(display_.display(), client, wm_transient_for_);
  }
  if (window->type == WindowType::Dialog && transient_for != None) {
    position_transient_window(client);
  }
  return true;
}

bool WindowManager::set_window_override_redirect(Window client,
                                                 bool override_redirect) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->override_redirect = override_redirect;
  return true;
}

bool WindowManager::set_window_geometry(Window client, const WindowRect& rect) {
  return move_resize_window(client, rect.x, rect.y, rect.width, rect.height);
}

bool WindowManager::set_window_protocols(
    Window client, const std::vector<std::string>& protocols) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->protocols = protocols;
  std::vector<Atom> atoms;
  atoms.reserve(protocols.size());
  for (const std::string& protocol : protocols) {
    atoms.push_back(XInternAtom(display_.display(), protocol.c_str(), False));
  }
  XSetWMProtocols(display_.display(), client, atoms.data(),
                  static_cast<int>(atoms.size()));
  return true;
}

bool WindowManager::set_window_take_focus(Window client, bool take_focus) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->take_focus = take_focus;
  return true;
}

bool WindowManager::set_window_input(Window client, bool input) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->input = input;
  XWMHints hints{};
  hints.flags = InputHint;
  hints.input = input ? True : False;
  XSetWMHints(display_.display(), client, &hints);
  return true;
}

bool WindowManager::set_window_desktop(Window client, Window desktop) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->desktop = desktop;
  set_cardinal(display_.display(), client, "_NET_WM_DESKTOP",
               static_cast<long>(desktop));
  return true;
}

bool WindowManager::set_window_skip_taskbar(Window client, bool skip) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->skip_taskbar = skip;
  return true;
}

bool WindowManager::set_window_skip_pager(Window client, bool skip) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->skip_pager = skip;
  return true;
}

bool WindowManager::set_window_modal(Window client, bool modal) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->modal = modal;
  return true;
}

bool WindowManager::set_window_fullscreen(Window client, bool fullscreen) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->fullscreen = fullscreen;
  if (fullscreen) {
    Display* display = display_.display();
    XWindowAttributes attributes{};
    if (XGetWindowAttributes(display_.display(), client, &attributes)) {
      window->saved_width = attributes.width;
      window->saved_height = attributes.height;
      XMoveResizeWindow(display_.display(), client, 0, 0,
                        static_cast<unsigned int>(DisplayWidth(display, screen_)),
                        static_cast<unsigned int>(DisplayHeight(display, screen_)));
    }
  } else {
    move_resize_window(client, 0, 0, window->saved_width, window->saved_height);
  }
  return true;
}

bool WindowManager::set_window_maximized(Window client, bool vertical,
                                         bool horizontal) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->maximized_vert = vertical;
  window->maximized_horz = horizontal;
  return true;
}

bool WindowManager::set_window_hidden(Window client, bool hidden) {
  return hidden ? hide_window(client) : restore_window(client);
}

bool WindowManager::set_window_demands_attention(Window client, bool demands) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return false;
  }
  window->demands_attention = demands;
  return true;
}

void WindowManager::handle_event(XEvent& event) {
  if (!initialized_) {
    return;
  }
  WindowEvent window_event;
  switch (event.type) {
    case MapRequest: window_event.type = WindowEventType::MapRequestEvent; break;
    case MapNotify: window_event.type = WindowEventType::MapNotifyEvent; break;
    case UnmapNotify: window_event.type = WindowEventType::UnmapNotifyEvent; break;
    case ReparentNotify: window_event.type = WindowEventType::ReparentNotifyEvent; break;
    case ConfigureRequest: window_event.type = WindowEventType::ConfigureRequestEvent; break;
    case ConfigureNotify: window_event.type = WindowEventType::ConfigureNotifyEvent; break;
    case DestroyNotify: window_event.type = WindowEventType::DestroyNotifyEvent; break;
    case PropertyNotify: window_event.type = WindowEventType::PropertyNotifyEvent; break;
    case ClientMessage: window_event.type = WindowEventType::ClientMessageEvent; break;
    case FocusIn: window_event.type = WindowEventType::FocusInEvent; break;
    case FocusOut: window_event.type = WindowEventType::FocusOutEvent; break;
    case EnterNotify: window_event.type = WindowEventType::EnterNotifyEvent; break;
    case LeaveNotify: window_event.type = WindowEventType::LeaveNotifyEvent; break;
    case SelectionClear: window_event.type = WindowEventType::SelectionClearEvent; break;
    case VisibilityNotify: window_event.type = WindowEventType::VisibilityNotifyEvent; break;
    case CreateNotify: window_event.type = WindowEventType::CreateNotifyEvent; break;
    case CirculateRequest: window_event.type = WindowEventType::CirculateRequestEvent; break;
    default: window_event.type = WindowEventType::Other; break;
  }
  window_event.xevent = event;

  switch (event.type) {
    case MapRequest: {
      const Window client = event.xmaprequest.window;
      XWindowAttributes attributes{};
      if (!XGetWindowAttributes(display_.display(), client, &attributes)) {
        break;
      }
      if (attributes.override_redirect) {
        XMapWindow(display_.display(), client);
        break;
      }
      if (!manage_window(client)) {
        XMapWindow(display_.display(), client);
        break;
      }
      ManagedWindow* window = registry_.find(client);
      if (window != nullptr && auto_embed_ && is_embedded_type(window->type) &&
          window->transient_for == None) {
        embed_window(client);
      }
      if (window != nullptr && window->type == WindowType::Dialog &&
          window->transient_for != None) {
        position_transient_window(client);
      }
      XMapWindow(display_.display(), client);
      activate_window(client);
      break;
    }
    case MapNotify: {
      const Window client = event.xmap.window;
      if (ManagedWindow* window = registry_.find(client)) {
        window->mapped = true;
        window->viewable = true;
        if (window->state == WindowState::Hidden ||
            window->state == WindowState::Minimized) {
          window->state = window->embedded ? WindowState::Embedded
                                           : WindowState::Managed;
        }
        update_ewmh();
      }
      break;
    }
    case UnmapNotify: {
      const Window client = event.xunmap.window;
      if (ManagedWindow* window = registry_.find(client)) {
        if (window->embedded && parent_of(display_.display(), client) ==
                                    host_window_) {
          break;
        }
        window->mapped = false;
        window->viewable = false;
        if (!window->hidden) {
          window->state = WindowState::Hidden;
          window->hidden = true;
        }
        if (focus_.is_active(client)) {
          focus_.clear();
        }
        update_ewmh();
      }
      break;
    }
    case ReparentNotify: {
      const Window client = event.xreparent.window;
      if (ManagedWindow* window = registry_.find(client)) {
        window->embedded = event.xreparent.parent == host_window_;
        window->state = window->embedded ? WindowState::Embedded
                                         : WindowState::Managed;
      }
      break;
    }
    case ConfigureRequest: {
      const Window client = event.xconfigurerequest.window;
      XWindowAttributes attributes{};
      if (!XGetWindowAttributes(display_.display(), client, &attributes)) {
        break;
      }
      if (attributes.override_redirect) {
        XWindowChanges changes{};
        changes.x = event.xconfigurerequest.x;
        changes.y = event.xconfigurerequest.y;
        changes.width = event.xconfigurerequest.width;
        changes.height = event.xconfigurerequest.height;
        changes.border_width = event.xconfigurerequest.border_width;
        changes.sibling = event.xconfigurerequest.above;
        changes.stack_mode = event.xconfigurerequest.detail;
        XConfigureWindow(display_.display(), client,
                         event.xconfigurerequest.value_mask, &changes);
        break;
      }
      ManagedWindow* window = registry_.find(client);
      if (window == nullptr) {
        manage_window(client);
        window = registry_.find(client);
      }
      if (window == nullptr) {
        break;
      }
      if (window->embedded) {
        move_resize_window(client, 0, 0, window->width, window->height);
      } else {
        XWindowChanges changes{};
        long mask = event.xconfigurerequest.value_mask;
        changes.x = event.xconfigurerequest.x;
        changes.y = event.xconfigurerequest.y;
        changes.width = event.xconfigurerequest.width;
        changes.height = event.xconfigurerequest.height;
        changes.border_width = event.xconfigurerequest.border_width;
        changes.sibling = event.xconfigurerequest.above;
        changes.stack_mode = event.xconfigurerequest.detail;
        apply_size_hints(*window, changes, &mask);
        XConfigureWindow(display_.display(), client, mask, &changes);
      }
      XSync(display_.display(), False);
      break;
    }
    case ConfigureNotify: {
      const Window client = event.xconfigure.window;
      if (ManagedWindow* window = registry_.find(client)) {
        window->x = event.xconfigure.x;
        window->y = event.xconfigure.y;
        window->width = event.xconfigure.width;
        window->height = event.xconfigure.height;
        window->border_width = event.xconfigure.border_width;
        if (window->transient_for == None) {
          position_transient_windows(client);
        }
      }
      break;
    }
    case DestroyNotify: {
      const Window client = event.xdestroywindow.window;
      if (registry_.contains(client)) {
        const Window next = focus_after_close(client);
        unmanage_window(client);
        if (next != None) {
          activate_window(next);
        } else {
          focus_.clear();
          update_ewmh();
        }
      }
      break;
    }
    case PropertyNotify:
      handle_property_notify(event);
      break;
    case ClientMessage:
      handle_client_message(event);
      break;
    case FocusIn: {
      const Window client = event.xfocus.window;
      if (registry_.contains(client) && !focus_.is_active(client)) {
        activate_window(client);
      }
      break;
    }
    case FocusOut: {
      const Window client = event.xfocus.window;
      if (focus_.is_active(client)) {
        focus_.clear();
        update_ewmh();
      }
      break;
    }
    case EnterNotify: {
      const Window client = event.xcrossing.window;
      if (registry_.contains(client) && !focus_.is_active(client)) {
        activate_window(client);
      }
      break;
    }
    case SelectionClear:
      handle_selection_clear(event);
      break;
    default:
      break;
  }
  emit(window_event);
}

bool WindowManager::dispatch_event(const XEvent& event) {
  XEvent copy = event;
  handle_event(copy);
  return initialized_;
}

void WindowManager::set_event_callback(EventCallback callback) {
  callback_ = std::move(callback);
}

void WindowManager::set_host_window(Window host) {
  host_window_ = host;
}

namespace {
void set_client_state(Display* display, const ManagedWindow& window) {
  std::vector<Atom> states;
  if (window.hidden) states.push_back(XInternAtom(display, "_NET_WM_STATE_HIDDEN", False));
  if (window.modal) states.push_back(XInternAtom(display, "_NET_WM_STATE_MODAL", False));
  if (window.skip_taskbar) states.push_back(XInternAtom(display, "_NET_WM_STATE_SKIP_TASKBAR", False));
  if (window.skip_pager) states.push_back(XInternAtom(display, "_NET_WM_STATE_SKIP_PAGER", False));
  if (window.fullscreen) states.push_back(XInternAtom(display, "_NET_WM_STATE_FULLSCREEN", False));
  if (window.maximized_vert) states.push_back(XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_VERT", False));
  if (window.maximized_horz) states.push_back(XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_HORZ", False));
  if (window.demands_attention) states.push_back(XInternAtom(display, "_NET_WM_STATE_DEMANDS_ATTENTION", False));
  if (states.empty()) {
    XDeleteProperty(display, window.window,
                    XInternAtom(display, "_NET_WM_STATE", False));
  } else {
    set_atom_list(display, window.window, "_NET_WM_STATE", states);
  }
}
}  // namespace

void WindowManager::update_ewmh() {
  if (!initialized_) {
    return;
  }
  publish_client_lists();
  publish_active_window();
  publish_desktop_state();
  for (Window client : registry_.clients()) {
    if (const ManagedWindow* window = registry_.find(client)) {
      set_client_state(display_.display(), *window);
    }
  }
}

void WindowManager::restore_windows_on_exit() {
  if (!initialized_ && !owns_selection_ && !owns_redirect_ &&
      wm_check_window_ == None) {
    return;
  }
  Display* display = display_.display();
  for (Window client : registry_.clients()) {
    ManagedWindow* window = registry_.find(client);
    if (window != nullptr && window->embedded) {
      x11::ReparentEngine reparent(display_);
      reparent.detach(client, window->saved_x, window->saved_y,
                      static_cast<unsigned int>(window->saved_width),
                      static_cast<unsigned int>(window->saved_height));
    }
    XRemoveFromSaveSet(display, client);
    if (window == nullptr || !window->hidden) {
      XMapWindow(display, client);
    }
  }
  clear_ewmh();
  if (owns_selection_ && wm_sn_ != None) {
    XSetSelectionOwner(display, wm_sn_, None, CurrentTime);
  }
  if (owns_redirect_) {
    x11::release_substructure_redirect(display_);
  }
  if (wm_check_window_ != None) {
    XDestroyWindow(display, wm_check_window_);
  }
  XSync(display, False);
  registry_.clear();
  focus_.clear();
}

void WindowManager::intern_atoms() {
  Display* display = display_.display();
  wm_protocols_ = XInternAtom(display, "WM_PROTOCOLS", False);
  wm_delete_window_ = XInternAtom(display, "WM_DELETE_WINDOW", False);
  wm_take_focus_ = XInternAtom(display, "WM_TAKE_FOCUS", False);
  wm_state_ = XInternAtom(display, "WM_STATE", False);
  wm_transient_for_ = XInternAtom(display, "WM_TRANSIENT_FOR", False);
  wm_hints_ = XInternAtom(display, "WM_HINTS", False);
  wm_normal_hints_ = XInternAtom(display, "WM_NORMAL_HINTS", False);
  wm_class_ = XInternAtom(display, "WM_CLASS", False);
  wm_name_ = XInternAtom(display, "WM_NAME", False);
  net_supporting_wm_check_ =
      XInternAtom(display, "_NET_SUPPORTING_WM_CHECK", False);
  net_supported_ = XInternAtom(display, "_NET_SUPPORTED", False);
  net_wm_name_ = XInternAtom(display, "_NET_WM_NAME", False);
  net_client_list_ = XInternAtom(display, "_NET_CLIENT_LIST", False);
  net_client_list_stacking_ =
      XInternAtom(display, "_NET_CLIENT_LIST_STACKING", False);
  net_active_window_ = XInternAtom(display, "_NET_ACTIVE_WINDOW", False);
  net_wm_pid_ = XInternAtom(display, "_NET_WM_PID", False);
  net_wm_window_type_ = XInternAtom(display, "_NET_WM_WINDOW_TYPE", False);
  net_wm_state_ = XInternAtom(display, "_NET_WM_STATE", False);
  net_wm_desktop_ = XInternAtom(display, "_NET_WM_DESKTOP", False);
  net_close_window_ = XInternAtom(display, "_NET_CLOSE_WINDOW", False);
  net_moveresize_window_ =
      XInternAtom(display, "_NET_MOVERESIZE_WINDOW", False);
  net_request_frame_extents_ =
      XInternAtom(display, "_NET_REQUEST_FRAME_EXTENTS", False);
  net_frame_extents_ = XInternAtom(display, "_NET_FRAME_EXTENTS", False);
  net_current_desktop_ = XInternAtom(display, "_NET_CURRENT_DESKTOP", False);
  net_number_of_desktops_ =
      XInternAtom(display, "_NET_NUMBER_OF_DESKTOPS", False);
  net_desktop_names_ = XInternAtom(display, "_NET_DESKTOP_NAMES", False);
  net_workarea_ = XInternAtom(display, "_NET_WORKAREA", False);
  net_showing_desktop_ = XInternAtom(display, "_NET_SHOWING_DESKTOP", False);
  net_wm_state_hidden_ = XInternAtom(display, "_NET_WM_STATE_HIDDEN", False);
  net_wm_state_focused_ =
      XInternAtom(display, "_NET_WM_STATE_FOCUSED", False);
  net_wm_state_modal_ = XInternAtom(display, "_NET_WM_STATE_MODAL", False);
  net_wm_state_skip_taskbar_ =
      XInternAtom(display, "_NET_WM_STATE_SKIP_TASKBAR", False);
  net_wm_state_skip_pager_ =
      XInternAtom(display, "_NET_WM_STATE_SKIP_PAGER", False);
  net_wm_state_above_ = XInternAtom(display, "_NET_WM_STATE_ABOVE", False);
  net_wm_state_below_ = XInternAtom(display, "_NET_WM_STATE_BELOW", False);
  net_wm_state_fullscreen_ =
      XInternAtom(display, "_NET_WM_STATE_FULLSCREEN", False);
  net_wm_state_maximized_vert_ =
      XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_VERT", False);
  net_wm_state_maximized_horz_ =
      XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_HORZ", False);
  net_wm_state_demands_attention_ =
      XInternAtom(display, "_NET_WM_STATE_DEMANDS_ATTENTION", False);
  utf8_string_ = XInternAtom(display, "UTF8_STRING", False);
}

void WindowManager::select_root_events() {
  XSelectInput(display_.display(), root_,
               SubstructureRedirectMask | SubstructureNotifyMask |
                   StructureNotifyMask | PropertyChangeMask | FocusChangeMask);
}

void WindowManager::publish_supported_atoms() {
  Display* display = display_.display();
  std::vector<Atom> atoms = {
      net_supporting_wm_check_, net_supported_, net_wm_name_,
      net_client_list_, net_client_list_stacking_, net_active_window_,
      net_wm_pid_, net_wm_window_type_, net_wm_state_, net_wm_desktop_,
      net_close_window_, net_moveresize_window_, net_request_frame_extents_,
      net_frame_extents_, net_current_desktop_, net_number_of_desktops_,
      net_desktop_names_, net_workarea_, net_showing_desktop_,
      net_wm_state_hidden_, net_wm_state_focused_, net_wm_state_modal_,
      net_wm_state_skip_taskbar_, net_wm_state_skip_pager_,
      net_wm_state_fullscreen_, net_wm_state_maximized_vert_,
      net_wm_state_maximized_horz_, net_wm_state_demands_attention_};
  set_atom_list(display, root_, "_NET_SUPPORTED", atoms);
}

void WindowManager::publish_wm_check() {
  Display* display = display_.display();
  set_window_property(display, root_, "_NET_SUPPORTING_WM_CHECK",
                      wm_check_window_);
  set_window_property(display, wm_check_window_, "_NET_SUPPORTING_WM_CHECK",
                      wm_check_window_);
  set_text_property(display, wm_check_window_, "_NET_WM_NAME", "Loom",
                    utf8_string_);
  XStoreName(display, wm_check_window_, "Loom");
}

void WindowManager::publish_client_lists() {
  Display* display = display_.display();
  const std::vector<Window> clients = registry_.clients();
  set_window_list(display, root_, "_NET_CLIENT_LIST", clients);
  set_window_list(display, root_, "_NET_CLIENT_LIST_STACKING", clients);
}

void WindowManager::publish_active_window() {
  set_window_property(display_.display(), root_, "_NET_ACTIVE_WINDOW",
                      focus_.active());
}

void WindowManager::publish_desktop_state() {
  Display* display = display_.display();
  set_cardinal(display, root_, "_NET_CURRENT_DESKTOP", 0);
  set_cardinal(display, root_, "_NET_NUMBER_OF_DESKTOPS", 1);
  set_text_property(display, root_, "_NET_DESKTOP_NAMES", "Loom", utf8_string_);
  set_cardinal(display, root_, "_NET_SHOWING_DESKTOP", 0);
  const long workarea[4] = {
      0, 0, DisplayWidth(display, screen_), DisplayHeight(display, screen_)};
  const Atom workarea_atom = XInternAtom(display, "_NET_WORKAREA", False);
  if (workarea_atom != None) {
    XChangeProperty(display, root_, workarea_atom, XA_CARDINAL, 32,
                    PropModeReplace,
                    reinterpret_cast<const unsigned char*>(workarea), 4);
  }
}

void WindowManager::clear_ewmh() {
  Display* display = display_.display();
  const char* properties[] = {
      "_NET_SUPPORTING_WM_CHECK", "_NET_SUPPORTED", "_NET_CLIENT_LIST",
      "_NET_CLIENT_LIST_STACKING", "_NET_ACTIVE_WINDOW", "_NET_CURRENT_DESKTOP",
      "_NET_NUMBER_OF_DESKTOPS", "_NET_DESKTOP_NAMES", "_NET_WORKAREA",
      "_NET_SHOWING_DESKTOP"};
  for (const char* property_name : properties) {
    const Atom property = XInternAtom(display, property_name, False);
    if (property != None) {
      XDeleteProperty(display, root_, property);
    }
  }
  XDeleteProperty(display, wm_check_window_, net_supporting_wm_check_);
  XDeleteProperty(display, wm_check_window_, net_wm_name_);
  XDeleteProperty(display, wm_check_window_, wm_name_);
}

void WindowManager::refresh_managed_window(Window client) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return;
  }
  Display* display = display_.display();
  XWindowAttributes attributes{};
  if (!XGetWindowAttributes(display, client, &attributes)) {
    return;
  }
  window->mapped = attributes.map_state != IsUnmapped;
  window->viewable = attributes.map_state == IsViewable;
  window->override_redirect = attributes.override_redirect != 0;
  window->x = attributes.x;
  window->y = attributes.y;
  window->width = attributes.width;
  window->height = attributes.height;
  window->border_width = attributes.border_width;

  char* name = nullptr;
  if (XFetchName(display, client, &name) && name != nullptr) {
    window->name = name;
    XFree(name);
  }
  const std::string net_name = read_string_property(display, client,
                                                    "_NET_WM_NAME");
  window->title = net_name.empty() ? window->name : net_name;
  XClassHint class_hint{};
  if (XGetClassHint(display, client, &class_hint)) {
    window->wm_class = class_hint.res_class != nullptr ? class_hint.res_class
                                                       : "";
    if (class_hint.res_name != nullptr) XFree(class_hint.res_name);
    if (class_hint.res_class != nullptr) XFree(class_hint.res_class);
  }

  const Window previous_transient_for = window->transient_for;
  const WindowType previous_type = window->type;
  Window transient_for = None;
  if (XGetTransientForHint(display, client, &transient_for)) {
    window->transient_for = transient_for;
  } else {
    window->transient_for = None;
  }

  std::vector<Atom> type_atoms;
  if (read_atom_list_property(display, client, "_NET_WM_WINDOW_TYPE",
                              &type_atoms)) {
    window->type = window_type_from_atoms(display, type_atoms);
  }
  if (window->override_redirect) {
    window->type = WindowType::OverrideRedirect;
  }
  if (window->transient_for != previous_transient_for ||
      (window->type == WindowType::Dialog &&
       previous_type != WindowType::Dialog)) {
    position_transient_window(client);
  }

  Atom* protocols = nullptr;
  int protocol_count = 0;
  if (XGetWMProtocols(display, client, &protocols, &protocol_count)) {
    window->protocols.clear();
    window->protocols.reserve(static_cast<std::size_t>(protocol_count));
    for (int index = 0; index < protocol_count; ++index) {
      window->protocols.push_back(atom_name(display, protocols[index]));
    }
    if (protocols != nullptr) XFree(protocols);
  }
  window->take_focus =
      std::find(window->protocols.begin(), window->protocols.end(),
                "WM_TAKE_FOCUS") != window->protocols.end();

  XWMHints* hints = XGetWMHints(display, client);
  if (hints != nullptr) {
    if ((hints->flags & InputHint) != 0) {
      window->input = hints->input != 0;
    }
    if ((hints->flags & StateHint) != 0 && hints->initial_state == IconicState) {
      window->hidden = true;
      window->state = WindowState::Minimized;
    }
    XFree(hints);
  }

  unsigned long pid = 0;
  if (read_cardinal_property(display, client, "_NET_WM_PID", &pid)) {
    window->pid = static_cast<pid_t>(pid);
  }
  unsigned long desktop = 0;
  if (read_cardinal_property(display, client, "_NET_WM_DESKTOP", &desktop)) {
    window->desktop = desktop;
  }

  std::vector<Atom> states;
  if (read_atom_list_property(display, client, "_NET_WM_STATE", &states)) {
    for (Atom atom : states) {
      const std::string state_name = atom_name(display, atom);
      if (state_name == "_NET_WM_STATE_HIDDEN") window->hidden = true;
      if (state_name == "_NET_WM_STATE_MODAL") window->modal = true;
      if (state_name == "_NET_WM_STATE_SKIP_TASKBAR") window->skip_taskbar = true;
      if (state_name == "_NET_WM_STATE_SKIP_PAGER") window->skip_pager = true;
      if (state_name == "_NET_WM_STATE_FULLSCREEN") window->fullscreen = true;
      if (state_name == "_NET_WM_STATE_MAXIMIZED_VERT") {
        window->maximized_vert = true;
      }
      if (state_name == "_NET_WM_STATE_MAXIMIZED_HORZ") {
        window->maximized_horz = true;
      }
      if (state_name == "_NET_WM_STATE_DEMANDS_ATTENTION") {
        window->demands_attention = true;
      }
    }
  }
}

void WindowManager::set_window_visibility(Window client, bool hidden,
                                           bool include_auxiliary) {
  ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return;
  }
  Display* display = display_.display();
  if (hidden) {
    if (!window->hidden) {
      XUnmapWindow(display, client);
      window->hidden = true;
      window->mapped = false;
      window->viewable = false;
      window->state = WindowState::Hidden;
    }
    if (focus_.is_active(client)) {
      const Window parent = window->transient_for;
      if (parent != None && registry_.contains(parent)) {
        const ManagedWindow* parent_window = registry_.find(parent);
        if (parent_window != nullptr && !parent_window->hidden) {
          activate_window(parent);
        } else {
          focus_.clear();
          update_ewmh();
        }
      } else {
        focus_.clear();
        update_ewmh();
      }
    }
    if (include_auxiliary) {
      for (const ManagedWindow* child : registry_.all()) {
        if (child->transient_for == client && !child->hidden) {
          set_window_visibility(child->window, true, true);
          ManagedWindow* child_window = registry_.find(child->window);
          if (child_window != nullptr) {
            child_window->hidden_by_parent = true;
          }
        }
      }
    }
    update_ewmh();
    return;
  }

  if (window->hidden) {
    XMapWindow(display, client);
    window->hidden = false;
    window->mapped = true;
    window->viewable = true;
    window->state = window->embedded ? WindowState::Embedded
                                     : WindowState::Managed;
  }
  window->hidden_by_parent = false;
  if (include_auxiliary) {
    for (const ManagedWindow* child : registry_.all()) {
      if (child->transient_for == client && child->hidden_by_parent) {
        set_window_visibility(child->window, false, true);
      }
    }
  }
  update_ewmh();
}

void WindowManager::position_transient_window(Window client) {
  ManagedWindow* dialog = registry_.find(client);
  if (dialog == nullptr || dialog->transient_for == None) {
    return;
  }
  const ManagedWindow* parent = registry_.find(dialog->transient_for);
  if (parent == nullptr) {
    return;
  }
  Display* display = display_.display();
  XWindowAttributes parent_attributes{};
  if (!XGetWindowAttributes(display, parent->window, &parent_attributes)) {
    return;
  }
  int root_x = 0;
  int root_y = 0;
  Window child = None;
  if (!XTranslateCoordinates(display, parent->window, root_, 0, 0, &root_x,
                             &root_y, &child)) {
    return;
  }
  const int x = root_x + std::max(0, (parent_attributes.width - dialog->width) / 2);
  const int y = root_y + std::max(0, (parent_attributes.height - dialog->height) / 2);
  XMoveWindow(display, client, x, y);
  dialog->x = x;
  dialog->y = y;
  XRaiseWindow(display, client);
  XSync(display, False);
}

void WindowManager::position_transient_windows(Window parent) {
  for (const ManagedWindow* child : registry_.all()) {
    if (child->transient_for == parent) {
      position_transient_window(child->window);
    }
  }
}

void WindowManager::raise_transient_windows(Window parent) {
  Display* display = display_.display();
  for (const ManagedWindow* child : registry_.all()) {
    if (child->transient_for == parent && !child->hidden) {
      XRaiseWindow(display, child->window);
    }
  }
}

Window WindowManager::focus_after_close(Window client) const {
  const ManagedWindow* window = registry_.find(client);
  if (window == nullptr) {
    return next_focus_candidate();
  }
  const Window parent = window->transient_for;
  if (parent != None && registry_.contains(parent)) {
    const ManagedWindow* parent_window = registry_.find(parent);
    if (parent_window != nullptr && !parent_window->hidden) {
      return parent;
    }
  }
  return next_focus_candidate();
}

void WindowManager::apply_size_hints(ManagedWindow& window,
                                     XWindowChanges& changes, long* mask) {
  if (mask == nullptr) {
    return;
  }
  Display* display = display_.display();
  XSizeHints hints{};
  long supplied = 0;
  if (!XGetWMNormalHints(display, window.window, &hints, &supplied)) {
    return;
  }
  if ((hints.flags & PMinSize) != 0) {
    changes.width = std::max(changes.width, hints.min_width);
    changes.height = std::max(changes.height, hints.min_height);
  }
  if ((hints.flags & PMaxSize) != 0) {
    changes.width = std::min(changes.width, hints.max_width);
    changes.height = std::min(changes.height, hints.max_height);
  }
  if ((hints.flags & PResizeInc) != 0 && hints.width_inc > 0 &&
      hints.height_inc > 0) {
    changes.width = ((changes.width + hints.width_inc - 1) / hints.width_inc) *
                    hints.width_inc;
    changes.height = ((changes.height + hints.height_inc - 1) /
                      hints.height_inc) *
                     hints.height_inc;
  }
  *mask |= CWWidth | CWHeight;
}

void WindowManager::handle_client_message(const XEvent& event) {
  Display* display = display_.display();
  const Atom message_type = event.xclient.message_type;
  const Window client = event.xclient.window;
  if (message_type == net_close_window_) {
    send_delete(client);
    return;
  }
  if (message_type == net_active_window_) {
    activate_window(client);
    return;
  }
  if (message_type == net_moveresize_window_) {
    const long* data = event.xclient.data.l;
    const long gravity = data[0] & 0xff;
    const long flags = (data[0] >> 8) & 0xff;
    int x = static_cast<int>(data[2]);
    int y = static_cast<int>(data[3]);
    int width = static_cast<int>(data[4]);
    int height = static_cast<int>(data[5]);
    if ((flags & (1 << 0)) == 0) x = 0;
    if ((flags & (1 << 1)) == 0) y = 0;
    const ManagedWindow* managed = registry_.find(client);
    if (managed == nullptr) return;
    if ((flags & (1 << 2)) == 0) width = managed->width;
    if ((flags & (1 << 3)) == 0) height = managed->height;
    if (gravity == NorthWestGravity || gravity == StaticGravity) {
      move_resize_window(client, x, y, width, height);
    }
    return;
  }
  if (message_type == net_wm_state_) {
    const long action = event.xclient.data.l[0];
    const Atom first = static_cast<Atom>(event.xclient.data.l[1]);
    const Atom second = static_cast<Atom>(event.xclient.data.l[2]);
    ManagedWindow* window = registry_.find(client);
    if (window == nullptr) return;
    for (Atom atom : {first, second}) {
      if (atom == None) continue;
      const std::string name = atom_name(display, atom);
      bool* target = nullptr;
      if (name == "_NET_WM_STATE_HIDDEN") target = &window->hidden;
      else if (name == "_NET_WM_STATE_MODAL") target = &window->modal;
      else if (name == "_NET_WM_STATE_SKIP_TASKBAR") target = &window->skip_taskbar;
      else if (name == "_NET_WM_STATE_SKIP_PAGER") target = &window->skip_pager;
      else if (name == "_NET_WM_STATE_FULLSCREEN") target = &window->fullscreen;
      else if (name == "_NET_WM_STATE_MAXIMIZED_VERT") target = &window->maximized_vert;
      else if (name == "_NET_WM_STATE_MAXIMIZED_HORZ") target = &window->maximized_horz;
      else if (name == "_NET_WM_STATE_DEMANDS_ATTENTION") target = &window->demands_attention;
      if (target != nullptr) {
        if (action == 1) *target = true;
        else if (action == 0) *target = false;
        else if (action == 2) *target = !*target;
      }
    }
    update_ewmh();
    return;
  }
  if (message_type == wm_protocols_ &&
      static_cast<Atom>(event.xclient.data.l[0]) == wm_take_focus_) {
    activate_window(client);
  }
}

void WindowManager::handle_property_notify(const XEvent& event) {
  const Window client = event.xproperty.window;
  if (registry_.contains(client)) {
    refresh_managed_window(client);
  }
}

void WindowManager::handle_selection_clear(const XEvent& event) {
  if (event.xselectionclear.selection != wm_sn_) {
    return;
  }
  owns_selection_ = false;
  initialized_ = false;
  last_error_ = "WM_S" + std::to_string(screen_) + " selection lost";
  restore_windows_on_exit();
}

void WindowManager::emit(const WindowEvent& event) {
  if (callback_) {
    callback_(event);
  }
}

Window WindowManager::next_focus_candidate() const {
  const std::vector<Window> clients = registry_.clients();
  for (auto it = clients.rbegin(); it != clients.rend(); ++it) {
    const ManagedWindow* window = registry_.find(*it);
    if (window != nullptr && !window->hidden &&
        window->state != WindowState::Minimized &&
        window->state != WindowState::Hidden) {
      return *it;
    }
  }
  return None;
}

}  // namespace loom::desktop
