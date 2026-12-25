#pragma once

#include "loom/desktop/config.h"
#include "loom/desktop/embedding_policy.h"
#include "loom/desktop/logging.h"
#include <X11/Xlib.h>
#include "loom/graphics/layout.h"
#include "loom/graphics/monitors.h"
#include "loom/graphics/renderer.h"
#include "loom/graphics/roles.h"
#include "loom/graphics3d/camera.h"
#include "loom/graphics3d/renderer.h"
#include "loom/graphics3d/scene.h"
#include "loom/x11/display.h"
#include "loom/x11/window.h"
#include "loom/x11/wm.h"
#include "loom/x11/embedding.h"
#include "loom/desktop/window_manager.h"
#include "loom/desktop/application_host.h"

#include "loom/platform/event.h"
#include "loom/object/object.h"
#include "loom/task/task.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <sys/types.h>

namespace loom::platform {
class EventStore;
class QuestionStore;
}

namespace loom::object {
class ObjectStore;
}

namespace loom::task {
class TaskStore;
}

namespace loom::brain {
class Brain;
class StateCollector;
}

namespace loom::schedule {
class Scheduler;
}

namespace loom::interaction {
class ShortcutRegistry;
class OperationEngine;
}

namespace loom::integration {
class ApplicationRegistry;
}

namespace loom::desktop {

// A structural layout container inside the desktop main window. Only
// visibility/geometry structure is provided in P1; layout algorithms are P2.
struct LayoutContainer {
  Window window = None;
  std::string name;
  bool visible = true;
  // Desired geometry computed by the layout engine (updated on resize /
  // ConfigureNotify / display change), used to sync the X11 child window.
  int x = 0, y = 0, w = 0, h = 0;
};

// Loom desktop: unified desktop main window + basic layout containers +
// central application host container. Embedded applications are reparented
// under the central container (real X11 embedding) and their launched processes
// are tracked for safe teardown on exit (never kill unrelated processes).
class LoomDesktop {
 public:
  // Embedded application run: one independent activity interval per launch.
  // Lifecycle state is persisted through the shared EventStore
  // (`app.lifecycle` events) and restored on boot so history survives
  // restarts.
  struct AppRun {
    std::string activity_id;
    std::string application_id;
    std::string label;
    pid_t pid = 0;
    uint64_t window_id = 0;
    int64_t start_ms = 0;
    int64_t end_ms = 0;
    std::string status;  // Starting|Running|Exited|Crashed|Unknown
    std::string exit_reason;
    std::string session_id;
    std::string correlation_id;
  };

  // P8.3: timeline data model. Intervals are projected from real persisted
  // events (app lifecycle, tasks, configuration) and never guessed by the
  // renderer. Tracks group intervals by source; the viewport is the current
  // time window. All times are Unix epoch milliseconds.
  struct TimelineInterval {
    std::string interval_id;
    std::string track_id;
    std::string activity_id;
    std::string object_id;
    std::string label;
    int64_t start_ms = 0;
    int64_t end_ms = 0;  // 0 = open (still running)
    std::string status;
    std::string source_type;  // app|task|event|config
  };

  struct TimelineTrack {
    std::string track_id;
    std::string label;
    std::string type;  // main|app|task
    int order = 0;
    bool visible = true;
  };

  struct TimelineViewport {
    int64_t start_ms = 0;
    int64_t end_ms = 0;
    double zoom = 1.0;
    int64_t offset_ms = 0;
  };

  explicit LoomDesktop(const DesktopConfig& config, Logging* logger = nullptr);
  ~LoomDesktop();

  LoomDesktop(const LoomDesktop&) = delete;
  LoomDesktop& operator=(const LoomDesktop&) = delete;

  // Creates the unified desktop main window and the basic layout containers
  // (header, navigation, central viewport/host, context, timeline).
  void create_layout();

  // Launches an embedded application (default xterm) and reparents it into
  // the central container; registers the launched process with the policy.
  void embed_xterm(bool force = true);

  // Launches an embedded application by label (e.g. "xterm", "emacs") and
  // reparents its window into the central container; registers the launched
  // process with the policy. Application switching (P0-C).
  void embed_application(
      const std::string& label,
      const std::vector<std::string>& launch_args = {},
      const std::vector<std::pair<std::string, std::string>>* extra_env =
          nullptr);

  // Embeds the application recorded in the profile (`central_app`), if any.
  // Used at startup so the central viewport restores the user's choice
  // instead of always launching xterm.
  void embed_central_application();

  // Detaches and hides every embedded client, leaving the central viewport
  // to the pure 3D scene.
  void close_embedded_applications();

  // Moves the X input focus to the current embedded application (or back to
  // the desktop main window when no app is embedded). Keeps keyboard input
  // flowing into vim/emacs while the central viewport is active.
  void focus_embedded_application();

  // Shows or hides every embedded client window. Used while the command
  // interface / help owns the central viewport so the rendered command output
  // is not covered by the embedded application.
  void set_embedded_visible(bool visible);

  // Named launch box: environment variables, command and arguments used to
  // start an application into the central viewport (`box <name> run`).
  struct LaunchBox {
    std::string name;
    std::vector<std::pair<std::string, std::string>> envs;
    std::string command;
    std::vector<std::string> args;
  };
  LaunchBox* find_box(const std::string& name);
  LaunchBox& ensure_box(const std::string& name);

  // Initializes the P2 graphics layer: layout engine, Cairo/Pango renderer
  // for region windows, frame statistics, display roles and a background
  // monitor scan (never blocks the UI event loop).
  void init_graphics();

  // Creates one GLX spatial panel per visible layout region (ADR-0007).
  // Failures are isolated per panel: the desktop keeps its Cairo fallback.
  void init_spatial_panels();

  // ADR-0008: binds the bootstrap-owned event store used by the timeline
  // region. The desktop never owns or closes the store; passing nullptr is
  // valid (tests) and keeps the timeline in its placeholder state.
  void set_event_store(loom::platform::EventStore* store);

  // Region content sources (ADR-0008 follow-up): navigation/context/timeline
  // read the bootstrap-owned object and task stores. nullptr is valid.
  void set_content_stores(loom::object::ObjectStore* objects,
                          loom::task::TaskStore* tasks);

  // Task services owned by SessionRuntime. The desktop never owns or closes
  // these pointers; passing nullptr keeps the desktop usable in tests.
  void set_task_services(loom::brain::Brain* brain,
                         loom::schedule::Scheduler* scheduler,
                         loom::interaction::OperationEngine* operations,
                         loom::platform::QuestionStore* questions);

  void set_application_registry(loom::integration::ApplicationRegistry* registry);
  loom::integration::ApplicationRegistry* application_registry() const {
    return application_registry_;
  }
  bool perform_application_action(
      const std::string& action, const std::string& application_id,
      const std::vector<std::string>& args,
      const std::vector<std::pair<std::string, std::string>>& env,
      int timeout_ms = 8000, std::string* error = nullptr);

  // Closes only the embedded run(s) belonging to `application_id`. Returns
  // false when no matching run is currently embedded.
  bool close_embedded_application(const std::string& application_id);

  // Executes one command through the same path as command mode. Intended for
  // integration tests and programmatic desktop control.
  void execute_command(const std::string& line);

  // Manual (Markdown book + HTML generation): opens a chapter in the central
  // viewport, or lists chapters when `chapter` is empty.
  void open_manual(const std::string& chapter);
  void close_manual();
  bool manual_open() const { return manual_open_; }
  const std::string& manual_title() const { return manual_title_; }
  const std::string& manual_text() const { return manual_text_; }
  void set_manual_dir(const std::string& dir) { manual_dir_ = dir; }
  std::string manual_dir() const;

  // Timeline history lookup by object or task id (events persisted in the
  // shared EventStore).
  std::vector<loom::platform::EventEnvelope> history_for(
      const std::string& kind, const std::string& id) const;

  // Main desktop window id, exposed for real-X11 command-mode tests.
  Window main_window_id() const { return main_window_id_; }

  // Workspace root used by the refresh shortcut (F4) to rescan objects.
  void set_workspace_root(const std::string& root);
  const std::string& workspace_root() const { return workspace_root_; }

  // Desktop profile (plain key=value text). Applied on boot and updated by
  // command-mode changes so a startx session keeps its settings.
  void set_profile_path(const std::string& path);
  // Persists the current profile and command history to disk (public so tests
  // and external control can flush state without a UI round-trip).
  void save_profile();
  void set_theme(int theme);  // 0 dark, 1 neon, 2 paper
  void set_camera_speed_scale(double scale);

  // Moves/resizes GLX panels after a layout change.
  void sync_spatial_panels();

  // Releases GLX panel windows/contexts before layout containers are reused.
  void destroy_spatial_panels();

  // True when at least one spatial panel was initialized successfully.
  bool spatial_enabled() const { return spatial_enabled_; }
  std::size_t spatial_panel_count() const { return spatial_panels_.size(); }

  // True when Loom owns SubstructureRedirect on the root window.
  bool window_manager_acquired() const { return window_manager_acquired_; }
  WindowManager* window_manager() const { return window_manager_.get(); }
  ApplicationHost* application_host() const { return application_host_.get(); }

  // Pumps the main window event loop until the window is closed or
  // destroyed (WM_DELETE_WINDOW). If timeout_ms > 0, closes cleanly after
  // the deadline (used by validation runs; same close path).
  bool pump_until_close(int timeout_ms = 0);

  // Pumps the main window event loop forever (interactive mode).
  void pump_forever();

  // Display-change / rebuild safety: destroys the layout region child
  // windows so no X11 resources leak after a monitor change or main window
  // rebuild (each container is RAII-owned).
  void destroy_layout_containers();

  // Sizes all layout region child windows to their current layout-engine
  // rects (required after window resize / display change / configure).
  void sync_layout_children();

  // Sizes the embedded application host and refreshes its embedded apps
  // (reparent/resize sync) when the central region changes geometry.
  void sync_embedded_applications();

  // Layout profile (P1.2): saves/restores region sizes and visibility.
  void save_layout_profile(const std::string& path);
  bool load_layout_profile(const std::string& path);
  // Restores a previously collapsed/expanded region from the saved layout.
  bool restore_layout_region(const std::string& name);
  bool adjust_layout_region(const std::string& name, int size);

  // Diagnostics (acceptance evidence): WM capability detection, main
  // window geometry, fullscreen state and monitor information.
  const x11::WmInfo& wm_info() const { return wm_info_; }
  const x11::WindowGeometry& main_window_geometry() const { return main_geometry_; }
  std::string fullscreen_state() const;
  const std::vector<graphics::MonitorInfo>& monitor_outputs() const {
    return monitors_.outputs();
  }

  // Applies the fullscreen mode to the main window (geometry, override-redirect
  // state, pointer focus).
  void apply_fullscreen_mode();

  // Handles main-window target events (P0-A): WM_FULLSCREEN request,
  // WM_UNMAPPING / UnmapNotify, MapNotify, ConfigureNotify and window
  // close/destroy. Returns true when the event is consumed by the desktop.
  bool handle_main_window_event(XEvent& event);
  void handle_window_manager_event(XEvent& event);

  // Releases the current fullscreen mapping (WM_UNMAPPING / UnmapNotify):
  // clears the fullscreen state and restores pointer focus to the main window.
  void revert_fullscreen();

  // Reconciles the main window geometry with a monitor output change.
  void resize_main_for_display_change(const graphics::Monitors::ScanResult& result,
                                      bool primary_changed);

  // Stores the latest monitor scan result and flags the UI loop to apply the
  // display change on its own idle iteration (P0-D: UI thread owns layout
  // reconciliation; monitor thread never mutates the layout model directly).
  void store_display_scan(const graphics::Monitors::ScanResult& result,
                          bool primary_changed);

  // Applies any pending display change using the latest scan result on the
  // UI/event thread (called from the event loops; never blocks the UI).
  void apply_pending_display_change();

  EmbeddingPolicy& embedding_policy() { return policy_; }

  const std::string& title() const { return title_; }

  // Diagnostic access to layout containers by index (0=header, 1=navigation,
  // 2=central, 3=context, 4=timeline).
  const LayoutContainer& container(int index) const { return layout_[index]; }

  // Embedded application target windows currently owned by the central host
  // (matched by launched PID); used to keep embedded apps resized/reattached
  // when the central region geometry changes (P1.3/P1.2).
  std::vector<uint64_t> embedded_targets() const { return embedded_targets_; }
  void set_embedded_target(uint64_t target) { embedded_targets_.push_back(target); }

  // Optional logger set by the bootstrap; used for diagnostics.
  Logging* logger() { return logger_; }

  // Access to the desktop X11 display connection (owned by the desktop).
  loom::x11::DisplayConnection* display_conn() { return &display_; }

  // Frame statistics summary (for shutdown diagnostics).
  std::string frame_stats_summary() const {
    return frame_stats_.summary();
  }

  // Public command entry for testing and external control.
  void exec_command(const std::string& line);
  void enter_command_mode();

  // Diagnostics / tests: unified command registry and lifecycle intervals.
  std::vector<std::string> command_names() const;
  // Test/diagnostic hook: candidates for the current command buffer.
  std::vector<std::string> command_completions(
      const std::string& buffer) const;
  // P8.9: per-application launch arguments (empty = built-in defaults).
  const std::map<std::string, std::vector<std::string>>& app_args() const {
    return app_args_;
  }
  // HUD text reference: the font size used for the central command/help
  // output and the current pagination state (0-based page / total pages).
  int hud_text_font_size() const { return hud_text_font_size_; }
  int hud_page() const { return hud_page_; }
  int hud_page_count() const { return hud_page_count_; }
  // Per-application environment variables (KEY=VALUE pairs).
  const std::map<std::string, std::vector<std::pair<std::string, std::string>>>&
  app_envs() const {
    return app_envs_;
  }
  std::string command_help_text(const std::string& topic) const;
  const std::vector<AppRun>& app_runs() const { return app_runs_; }
  const std::vector<std::string>& command_history() const {
    return command_history_;
  }
  // P8.3: timeline data model accessors (built from real persisted data).
  std::vector<TimelineInterval> timeline_intervals() const;
  std::vector<TimelineTrack> timeline_tracks() const;
  TimelineViewport timeline_viewport() const;

  // Test hook: apply a synthetic monitor scan through the same reconciliation
  // path used by the background monitor thread (multi-monitor / hotplug).
  void simulate_display_change(
      const std::vector<graphics::MonitorInfo>& outputs,
      bool primary_changed = true);

 private:
  void create_container(LayoutContainer& target);
  void application_rect(int& x, int& y, int& w, int& h) const;
  int render_spatial_panels();
  bool make_label_texture(const std::string& label, std::vector<uint8_t>& rgba,
                          int& width, int& height);
  // Multi-line variant used by the central command/help output area.
  bool make_text_block_texture(const std::vector<std::string>& lines,
                               std::vector<uint8_t>& rgba, int& width,
                               int& height, int max_text_w);
  bool measure_text_block(const std::vector<std::string>& lines,
                          int max_text_w, std::vector<int>& line_heights,
                          int& max_w, int& total_h) const;
  void change_hud_page(int delta);
  void show_feedback(const std::string& message);
  std::string resolve_manual_dir() const;
  void build_panel_scene(int index, graphics3d::Scene& scene,
                         graphics3d::Camera& camera);
  void update_panel_scene(int index, double time_seconds);
  // ADR-0008 timeline view: rebuilds the event-driven scene at a throttled
  // cadence and routes pointer/key events that target the timeline panel.
  void refresh_timeline_panel(bool force);
  void refresh_navigation_panel();
  void refresh_context_panel();
  void refresh_central_panel();
  void update_central_command_hud();
  void update_header_hud();
  void update_timeline_hud();
  void leave_command_mode();
  void open_help(const std::string& topic);
  void close_help();
  void update_command_hud();
  void run_desktop_command(const std::string& line);
  void reload_content();
  // Rebuilds app_runs_ from persisted `app.lifecycle` events (boot recovery).
  void restore_app_runs();
  // Window-level multi-instance: polls the X11 window tree for new top-level
  // windows belonging to already-tracked PIDs and records an extra AppRun for
  // each (so one process opening several windows produces several intervals).
  void poll_embedded_windows();
  // Closes the open activity interval for `activity_id` and persists it.
  void close_app_run(const std::string& activity_id,
                     const std::string& status,
                     const std::string& reason);
  // Command completion: returns candidates for the current buffer and applies
  // the selected one. Completion is derived from the unified command specs.
  std::vector<std::string> completion_candidates_for(
      const std::string& buffer) const;
  void apply_completion(const std::string& buffer);
  void show_completion_candidates();
  void apply_theme(int theme);
  std::string record_event(const std::string& type, const std::string& payload,
                           loom::platform::Severity severity =
                               loom::platform::Severity::Info,
                           const std::string& correlation_id = "",
                           const std::string& causation_id = "");
  void poll_scheduler_completion();
  void process_pending_application_actions();
  bool close_embedded_applications_matching(
      const std::string* application_id);
  void stop_scheduler();
  void apply_color_overrides();
  void apply_font_size();
  void handle_spatial_event(XEvent& event);
  void handle_desktop_key(XEvent& event);
  void install_shortcut_grabs();
  void rescan_workspace();
  void select_relative_object(int delta);
  int selected_object_index() const;
  int spatial_panel_for_window(Window window) const;

  x11::DisplayConnection display_;
  std::string title_;
  LayoutContainer layout_[5];  // header, navigation, central, context, timeline
  EmbeddingPolicy policy_;
  Logging* logger_ = nullptr;
  x11::WmInfo wm_info_;

  // Ownership of the unified desktop main window (keeps it alive for the
  // whole desktop lifetime).
  std::unique_ptr<x11::BasicWindow> main_window_;
  Window main_window_id_ = None;
  std::unique_ptr<WindowManager> window_manager_;
  std::unique_ptr<ApplicationHost> application_host_;

  // Tracked geometry of the main window (for configure/display change
  // sync) and fullscreen request state.
  int tracked_main_w_ = 0;
  int tracked_main_h_ = 0;
  int main_full_screen_w_ = 0;
  int main_full_screen_h_ = 0;
  bool fullscreen_active_ = false;
  // Fullscreen mode: "auto" (default: fullscreen when no EWMH WM),
  // "fullscreen" (always fullscreen, override-redirect when no WM),
  // "widget" (never fullscreen: widget-sized to monitor geometry).
  std::string fullscreen_mode_ = "auto";

  // Tracked geometry of the main window (for configure/display change
  // sync).
  x11::WindowGeometry main_geometry_;

  // Embedded application target window ids (ownership tracked for safe
  // teardown; only PIDs are signalled on cleanup_own()).
  std::vector<uint64_t> embedded_targets_;

  // Window id -> launched process id, so `app close` / F8 can terminate the
  // programs Loom started (never unrelated processes).
  std::vector<std::pair<uint64_t, pid_t>> embedded_pids_;

  // Label of the application shown in the central viewport; persisted as
  // `central_app` in the desktop profile ("" = no embedded app).
  std::string central_app_;

  // Embedded-app geometry: "full" (fill the host region) or "half" (keep
  // margins for auxiliary content). Persisted as `central_span`.
  std::string central_span_{"full"};

  // Which region hosts the embedded application: 1=navigation (left),
  // 2=central, 3=context (right). Persisted as `dock`.
  int dock_host_ = 2;

  // P0-D monitor/UI lifecycle separation: the monitor scan thread stores the
  // latest scan result when it detects a display change and signals the UI
  // loop to reconcile the layout on its own idle iteration. The layout model
  // itself is never mutated on the monitor thread (no shared-layout race with
  // the render/sync threads).
  std::mutex scan_mutex_;
  graphics::Monitors::ScanResult latest_scan_;
  bool display_change_pending_ = false;
  // Last scan seen by the monitor thread; only accessed by that thread so
  // change detection never races with the UI-thread snapshot above.
  std::vector<graphics::MonitorInfo> last_monitor_scan_outputs_;

  // P2 graphics layer.
  graphics::LayoutEngine layout_engine_;
  graphics::Renderer renderer_;
  graphics::FrameStats frame_stats_;
  graphics::Monitors monitors_;
  graphics::DisplayRoles roles_;
  std::thread monitor_thread_;
  bool monitor_running_ = false;

  // ADR-0007: GLX spatial panels embedded in the five layout regions.
  struct SpatialPanelState {
    std::unique_ptr<graphics3d::SpatialRenderer> renderer;
    graphics3d::Scene scene;
    graphics3d::Camera camera;
    bool enabled = false;
    int region_index = -1;
    bool camera_user_controlled = false;
    double camera_theta_x = 0.0;
    double camera_theta_y = 0.0;
    bool dragging_object = false;
    bool dragging_camera = false;
    bool panning_camera = false;
    bool moved = false;
    std::string drag_object_id;
    int drag_last_x = 0;
    int drag_last_y = 0;
    int down_x = 0;
    int down_y = 0;
  };
  std::vector<SpatialPanelState> spatial_panels_;
  bool spatial_enabled_ = false;
  bool window_manager_acquired_ = false;
  std::chrono::steady_clock::time_point spatial_start_time_;

  // ADR-0008: timeline region state (index 4). The view keeps a time window
  // and center in event-time milliseconds; replay advances a cursor instead
  // of following the newest event.
  struct TimelineViewState {
    int64_t window_ms = 10 * 60 * 1000;
    int64_t center_ms = 0;
    bool replay = false;
    double replay_cursor_ms = 0;
    std::string selected_event_id;
    bool dragging = false;
    int drag_start_x = 0;
    int drag_last_x = 0;
    int down_x = 0;
    int down_y = 0;
    bool moved = false;
    bool initialized = false;
    std::chrono::steady_clock::time_point last_refresh;
    std::vector<loom::platform::EventEnvelope> events;
    // Marker positions (normalized x, lane) rebuilt with the surface so
    // pointer hits can be mapped back to events without a 3D scene.
    struct MarkState {
      double x = 0.0;
      int lane = 0;
      int color = 0;
      int shape = 0;
    };
    std::vector<MarkState> marks;
    // Interval spans (normalized x range + lane) rebuilt with the surface so
    // pointer hits can be mapped back to real activity intervals.
    struct SpanState {
      double x0 = 0.0;
      double x1 = 0.0;
      int lane = 0;
      int color = 0;
      bool outline = false;
      std::string label;
      std::string interval_id;
      std::string activity_id;
      std::string source_type;
    };
    std::vector<SpanState> spans;
    std::string selected_interval_id;
    int lane_count = 1;
    // P8.8: cached projection of finished app intervals. Rebuilt only when
    // the run set changes; the renderer binary-searches the visible range so
    // long histories do not rescan every interval on each refresh.
    struct IntervalCacheEntry {
      int64_t start_ms = 0;
      int64_t end_ms = 0;
      int lane = 0;
      std::string label;
      std::string activity_id;
    };
    std::vector<IntervalCacheEntry> finished_intervals;
    std::vector<std::string> app_tracks;
  };
  TimelineViewState timeline_;
  loom::platform::EventStore* event_store_ = nullptr;
  double last_timeline_elapsed_ = 0.0;

  // Lifecycle intervals (one per launch) and the current session id.
  std::vector<AppRun> app_runs_;
  std::string session_id_;
  // Set whenever app_runs_ changes; cleared after the interval cache is
  // rebuilt so finished intervals are not re-projected on every refresh.
  bool runs_dirty_ = true;


  // Command-line completion / history state (single source: command specs).
  std::vector<std::string> completion_candidates_;
  std::size_t completion_index_ = 0;
  std::string completion_base_;
  std::string completion_prefix_;
  std::vector<std::string> command_history_;
  int history_cursor_ = -1;
  std::string history_draft_;

  // Region content sources and the bounded workspace scan root.
  loom::object::ObjectStore* object_store_ = nullptr;
  loom::task::TaskStore* task_store_ = nullptr;
  loom::brain::Brain* brain_ = nullptr;
  loom::schedule::Scheduler* scheduler_ = nullptr;
  loom::interaction::OperationEngine* operations_ = nullptr;
  loom::platform::QuestionStore* question_store_ = nullptr;
  std::string workspace_root_;
  std::vector<loom::object::Object> objects_;
  std::vector<loom::task::Task> tasks_;
  std::string selected_object_id_;
  std::unique_ptr<loom::interaction::ShortcutRegistry> shortcuts_;
  std::chrono::steady_clock::time_point last_overview_refresh_;
  std::string header_message_;
  std::chrono::steady_clock::time_point header_message_until_;
  bool command_mode_ = false;
  std::string command_buffer_;
  // Manual book state: Markdown chapters rendered in the central viewport.
  bool manual_open_ = false;
  std::string manual_title_;
  std::string manual_text_;
  std::string manual_dir_;
  bool help_open_ = false;
  std::string help_topic_;
  int saved_header_height_ = 30;
  int theme_ = 0;
  int font_size_ = 14;
  int hud_text_font_size_ = 14;
  int hud_page_ = 0;
  int hud_page_count_ = 1;
  double camera_speed_scale_ = 1.0;
  float override_colors_[5][3] = {};
  bool override_active_[5] = {};
  uint64_t event_counter_ = 0;
  std::vector<LaunchBox> boxes_;
  // Per-application launch arguments (P8.9: user-configurable defaults).
  // An empty vector means "use the built-in defaults".
  std::map<std::string, std::vector<std::string>> app_args_;
  // Per-application environment variables (KEY=VALUE pairs).
  std::map<std::string, std::vector<std::pair<std::string, std::string>>>
      app_envs_;
  // Pending board sizes loaded from the profile before create_layout().
  std::map<std::string, int> board_sizes_;
  std::string profile_path_;
  std::thread scheduler_thread_;
  std::atomic<bool> scheduler_running_{false};
  std::atomic<bool> scheduler_finished_{false};
  std::mutex scheduler_mutex_;
  std::string scheduler_report_;
  struct PendingAppAction {
    std::string action;
    std::string application_id;
    std::vector<std::string> args;
    std::vector<std::pair<std::string, std::string>> env;
    std::promise<std::pair<bool, std::string>> promise;
  };
  loom::integration::ApplicationRegistry* application_registry_ = nullptr;
  std::unique_ptr<loom::integration::ApplicationRegistry>
      owned_application_registry_;
  std::mutex app_action_mutex_;
  std::deque<std::shared_ptr<PendingAppAction>> pending_app_actions_;
  std::thread::id ui_thread_id_;
};

}  // namespace loom::desktop
