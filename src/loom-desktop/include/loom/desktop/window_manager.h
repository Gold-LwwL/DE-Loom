#pragma once

#include "loom/x11/display.h"
#include "loom/x11/embedding.h"

#include <X11/Xlib.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <sys/types.h>

namespace loom::desktop {

struct WindowRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

enum class WindowState {
  Created,
  Mapped,
  Managed,
  Embedded,
  Hidden,
  Minimized,
  Unmanaged,
  Destroyed,
};

enum class WindowType {
  Normal,
  Dialog,
  Utility,
  Toolbar,
  Menu,
  PopupMenu,
  DropdownMenu,
  Tooltip,
  Splash,
  Dock,
  Desktop,
  OverrideRedirect,
  Unknown,
};

struct ManagedWindow {
  Window window = None;
  Window frame = None;
  pid_t pid = 0;
  WindowState state = WindowState::Created;
  WindowType type = WindowType::Unknown;
  Window transient_for = None;
  Window desktop = 0;
  bool mapped = false;
  bool viewable = false;
  bool embedded = false;
  bool override_redirect = false;
  bool take_focus = false;
  bool input = true;
  bool skip_taskbar = false;
  bool skip_pager = false;
  bool modal = false;
  bool fullscreen = false;
  bool maximized_vert = false;
  bool maximized_horz = false;
  bool hidden = false;
  bool hidden_by_parent = false;
  bool demands_attention = false;
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  int border_width = 0;
  bool has_saved_geometry = false;
  int saved_x = 0;
  int saved_y = 0;
  int saved_width = 0;
  int saved_height = 0;
  int saved_border_width = 0;
  std::string title;
  std::string name;
  std::string wm_class;
  std::vector<std::string> protocols;
};

class WindowRegistry {
 public:
  bool add(const ManagedWindow& window);
  bool remove(Window window);
  ManagedWindow* find(Window window);
  const ManagedWindow* find(Window window) const;
  bool contains(Window window) const;
  std::vector<const ManagedWindow*> all() const;
  std::vector<Window> clients() const;
  std::vector<Window> stacking() const;
  void set_stacking(const std::vector<Window>& order);
  void clear();
  std::size_t count() const;

 private:
  std::map<Window, ManagedWindow> entries_;
  std::vector<Window> stack_;
};

class FocusManager {
 public:
  bool set_active(Window window);
  Window active() const { return active_; }
  bool clear();
  bool is_active(Window window) const { return window == active_; }

 private:
  Window active_ = None;
};

enum class WindowEventType {
  MapRequestEvent,
  MapNotifyEvent,
  UnmapNotifyEvent,
  ReparentNotifyEvent,
  ConfigureRequestEvent,
  ConfigureNotifyEvent,
  DestroyNotifyEvent,
  PropertyNotifyEvent,
  ClientMessageEvent,
  FocusInEvent,
  FocusOutEvent,
  EnterNotifyEvent,
  LeaveNotifyEvent,
  SelectionClearEvent,
  VisibilityNotifyEvent,
  CreateNotifyEvent,
  CirculateRequestEvent,
  Other,
};

struct WindowEvent {
  WindowEventType type = WindowEventType::Other;
  Window window = None;
  XEvent xevent{};
};

class WindowManager {
 public:
  using EventCallback = std::function<void(const WindowEvent&)>;

  WindowManager(x11::DisplayConnection& display, Window main_window);
  ~WindowManager();

  WindowManager(const WindowManager&) = delete;
  WindowManager& operator=(const WindowManager&) = delete;

  bool initialize(std::string* error = nullptr);
  void shutdown();

  bool manage_window(Window client);
  bool unmanage_window(Window client);
  bool embed_window(Window client);
  bool detach_window(Window client);
  bool resize_window(Window client, int width, int height);
  bool move_resize_window(Window client, int x, int y, int width, int height);
  bool activate_window(Window client);
  bool deactivate_window(Window client);
  bool hide_window(Window client);
  bool minimize_window(Window client);
  bool restore_window(Window client);
  bool close_window(Window client);
  bool send_delete(Window client);

  bool set_active_window(Window client);
  bool set_window_state(Window client, WindowState state);
  bool set_window_embedded(Window client, bool embedded);
  bool set_window_mapped(Window client, bool mapped);
  bool set_window_type(Window client, WindowType type);
  bool set_window_title(Window client, const std::string& title);
  bool set_window_class(Window client, const std::string& wm_class);
  bool set_window_pid(Window client, pid_t pid);
  bool set_window_transient_for(Window client, Window transient_for);
  bool set_window_override_redirect(Window client, bool override_redirect);
  bool set_window_geometry(Window client, const WindowRect& rect);
  bool set_window_protocols(Window client,
                            const std::vector<std::string>& protocols);
  bool set_window_take_focus(Window client, bool take_focus);
  bool set_window_input(Window client, bool input);
  bool set_window_desktop(Window client, Window desktop);
  bool set_window_skip_taskbar(Window client, bool skip);
  bool set_window_skip_pager(Window client, bool skip);
  bool set_window_modal(Window client, bool modal);
  bool set_window_fullscreen(Window client, bool fullscreen);
  bool set_window_maximized(Window client, bool vertical, bool horizontal);
  bool set_window_hidden(Window client, bool hidden);
  bool set_window_demands_attention(Window client, bool demands);

  void handle_event(XEvent& event);
  bool dispatch_event(const XEvent& event);

  void set_event_callback(EventCallback callback);
  void set_host_window(Window host);
  void set_auto_embed(bool auto_embed) { auto_embed_ = auto_embed; }
  bool auto_embed() const { return auto_embed_; }
  Window host_window() const { return host_window_; }
  Window main_window() const { return main_window_; }
  Window wm_check_window() const { return wm_check_window_; }
  Window active_window() const { return focus_.active(); }
  const FocusManager& focus_manager() const { return focus_; }
  FocusManager& focus_manager() { return focus_; }
  const WindowRegistry& registry() const { return registry_; }
  WindowRegistry& registry() { return registry_; }
  bool initialized() const { return initialized_; }
  bool owns_selection() const { return owns_selection_; }
  bool owns_redirect() const { return owns_redirect_; }
  const std::string& last_error() const { return last_error_; }

  void update_ewmh();
  void restore_windows_on_exit();

 private:
  void intern_atoms();
  void select_root_events();
  void publish_supported_atoms();
  void publish_wm_check();
  void publish_client_lists();
  void publish_active_window();
  void publish_desktop_state();
  void clear_ewmh();
  void refresh_managed_window(Window client);
  void set_window_visibility(Window client, bool hidden,
                             bool include_auxiliary);
  void position_transient_window(Window client);
  void position_transient_windows(Window parent);
  void raise_transient_windows(Window parent);
  Window focus_after_close(Window client) const;
  void apply_size_hints(ManagedWindow& window, XWindowChanges& changes,
                        long* mask);
  void handle_client_message(const XEvent& event);
  void handle_property_notify(const XEvent& event);
  void handle_selection_clear(const XEvent& event);
  void emit(const WindowEvent& event);
  Window next_focus_candidate() const;

  x11::DisplayConnection& display_;
  Window main_window_ = None;
  Window host_window_ = None;
  Window root_ = None;
  Window wm_check_window_ = None;
  int screen_ = 0;

  Atom wm_sn_ = None;
  Atom wm_protocols_ = None;
  Atom wm_delete_window_ = None;
  Atom wm_take_focus_ = None;
  Atom wm_state_ = None;
  Atom wm_transient_for_ = None;
  Atom wm_hints_ = None;
  Atom wm_normal_hints_ = None;
  Atom wm_class_ = None;
  Atom wm_name_ = None;
  Atom net_supporting_wm_check_ = None;
  Atom net_supported_ = None;
  Atom net_wm_name_ = None;
  Atom net_client_list_ = None;
  Atom net_client_list_stacking_ = None;
  Atom net_active_window_ = None;
  Atom net_wm_pid_ = None;
  Atom net_wm_window_type_ = None;
  Atom net_wm_state_ = None;
  Atom net_wm_desktop_ = None;
  Atom net_close_window_ = None;
  Atom net_moveresize_window_ = None;
  Atom net_request_frame_extents_ = None;
  Atom net_frame_extents_ = None;
  Atom net_current_desktop_ = None;
  Atom net_number_of_desktops_ = None;
  Atom net_desktop_names_ = None;
  Atom net_workarea_ = None;
  Atom net_showing_desktop_ = None;
  Atom net_wm_state_hidden_ = None;
  Atom net_wm_state_focused_ = None;
  Atom net_wm_state_modal_ = None;
  Atom net_wm_state_skip_taskbar_ = None;
  Atom net_wm_state_skip_pager_ = None;
  Atom net_wm_state_above_ = None;
  Atom net_wm_state_below_ = None;
  Atom net_wm_state_fullscreen_ = None;
  Atom net_wm_state_maximized_vert_ = None;
  Atom net_wm_state_maximized_horz_ = None;
  Atom net_wm_state_demands_attention_ = None;
  Atom utf8_string_ = None;

  WindowRegistry registry_;
  FocusManager focus_;
  EventCallback callback_;
  bool auto_embed_ = true;
  bool initialized_ = false;
  bool owns_selection_ = false;
  bool owns_redirect_ = false;
  std::string last_error_;
};

}  // namespace loom::desktop
