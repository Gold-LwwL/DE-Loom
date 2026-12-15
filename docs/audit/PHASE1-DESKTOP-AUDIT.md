# Phase 1 桌面运行时审计（PHASE1-DESKTOP-AUDIT）

- 审计时间：2026-12-05
- Git 分支：`feature/p0-validation`（目标分支，当前在 `feature/p0-validation`）
- 审计基线：工作区存在未提交修改（本阶段桌面实现 + 新增测试），未覆盖或丢弃这些未提交改动。
- 构建证据：`build/` 当前配置（Unix Makefiles，`-O3 -DNDEBUG`，测试目标通过 `add_compile_options(-UNDEBUG)` 固定断言可见）。
- 测试证据：`ctest` 20/20 通过（含本阶段新增 `desktop_layout`/`desktop_bootstrap`/`desktop_integration`，以及 `x11_basic_window`/`x11_reparent`/`x11_input_focus`）。
- 审查性质：只读审查已存在代码 + 已有未提交工作，用于判定本阶段 P0-A~P0-F 的完成程度，不新增设计决策。

## 0. 状态总览

| 维度 | 状态 |
|---|---|
| P0-A 主窗口与全屏 | 已实现（核心路径；含缺陷：WM_CM 全屏机制降级为几何 configure，未实现 XCHI_BASE_REDIRECT；销毁路径资源清理在测试中仅清内存归属） |
| P0-B 完整桌面布局 | 已实现（布局模型 + 引擎；含缺陷：`destroy_layout_containers` 仅清内存 window 引用，未销毁 X 窗口；重建路径仅清 embedded_targets 引用） |
| P0-C 中央应用容器 | 部分实现（事件驱动 PID 匹配 + reparent 已实现；异常退出/窗口被替换后的失效 target 清理存在缺陷：残留失效 Window ID） |
| P0-D Desktop Runtime Bootstrap | 部分实现（配置/日志/存储/字体 → Desktop → pump → 清理的顺序与错误处理已建立；EventBus/Object/Task/Scheduler/Brain/Integration 未接入） |
| P0-E Graphics 与渲染 | 已实现（统一区域坐标、Cairo/Pango、CJK 字体、未受左上角限制、渲染循环非阻塞） |
| P0-F 测试 | 已实现（主窗口/全屏/尺寸/Layout/多分辨率/中央容器/Reparent/应用退出/Window Destroy/Focus/Bootstrap 初始化关闭 均已有测试或 X11 工具测试） |
| 实际 X11 运行验收 | NOT VERIFIED（本机无 DISPLAY/Xvfb，无 X11 服务端可启动；仅做了构建与无头测试） |

## 1. 逐项状态判定（按 P0-A~P0-F）

> 判定口径：仅根据类名/接口存在性判定为“已实现”，必须同时有行为证据（代码逻辑 + 测试/工具验证）。

### P0-A 主窗口和全屏

- 已实现
  - 主窗口使用实际显示器尺寸：`create_layout()` 通过 `graphics::Monitors::scan()` 取主显示器实际 `w/h`（`src/loom-desktop/src/desktop.cc` `create_layout`），无 1920x1080 硬编码（仅无主显示器时的兜底默认值）。
  - X11 EWMH Fullscreen 能力：`x11::WmDetector` 检测根窗口 WM_CLASS/WM_CM/_NET_SUPPORTING_WM_CM（`src/loom-x11/src/wm.cc`）。
  - `WM_FULLSCREEN` 处理：`handle_main_window_event()` 识别 ClientMessage 的 `WM_FULLSCREEN`/`WM_UNMAPPING`，分别调用 `apply_fullscreen_mode()` / `revert_fullscreen()`（`desktop.cc`）。
  - 窗口创建/映射/关闭：`BasicWindow` 创建+`XMapWindow`；关闭走 `WM_DELETE_WINDOW` → `pump_until_close` 返回 → 析构销毁主窗口（`src/loom-x11/src/window.cc`、`desktop.cc` `pump_until_close`）。
  - ConfigureNotify：主窗口 ConfigureNotify 重新计算 layout、同步 region 子窗口与 embedded 应用（`handle_main_window_event`）。
  - 分辨率变化：`resize_main_for_display_change()` + 后台 monitor 扫描线程（3s 周期，仅主显示器变化时动作）同步主窗口与 layout（`desktop.cc` `init_graphics`/`resize_main_for_display_change`）。
  - 窗口尺寸变化：上述 ConfigureNotify 路径 + `sync_layout_children`/`sync_embedded_applications`。
  - 窗口销毁资源清理：`destroy_layout_containers()` 清 layout 容器与 embedded_targets；测试断言容器 window 引用被清（`tests/test_desktop_integration.cc`）。
  - startx 降级路径：无 EWMH 管理器的 startx 会话下，主窗口用几何 configure（border_width=0）实现全屏；有 WM_CM 时保留为普通映射客户端（不强行 override_redirect 伪装全屏）（`desktop.cc` `create_layout`/`apply_fullscreen_mode` 注释与实现）。
  - 缺陷：WM_CM（EWMH 客户端 shell）场景的全屏应走 XInput2 `XCHI_BASE_REDIRECT`，当前实现降级为几何 configure；本构建未暴露 `XGetClientProperty`/`XGetInputFocus` 等，该降级路径为已知限制（见“存在缺陷”D-1）。

### P0-B 完整桌面布局

- 已实现
  - 独立 Layout Model（`RegionSpec`/`RegionRect`）与 Layout Engine（`src/loom-graphics/include/loom/graphics/layout.h`、`src/loom-graphics/src/layout.cc`）。
  - 五个区域：header(top)/navigation(left)/central/context(right)/timeline(bottom)，统一属于主窗口（`desktop.cc` `create_layout` 在主窗口下创建子容器）。
  - 布局按实际屏幕尺寸计算：`resize(w,h)` 由窗口尺寸驱动，`central` 自动取剩余空间（`layout.cc` `recompute`）。
  - 区域尺寸调整：`adjust_region`（桌面层 `adjust_layout_region`）。
  - 折叠/展开：`collapse_region`/`restore_region`（引擎层；桌面层未提供折叠接口，属界面层缺口，非布局层缺失）。
  - 最小尺寸限制：`RegionSpec::min_size` + `adjust_region` clamp（`layout.h`/`layout.cc`）；测试覆盖（`tests/test_desktop_layout.cc`）。
  - 中央区域自动占据剩余空间：成立（测试断言 `center->w == w-left-right` 等）。
  - 布局不超出主窗口边界：`recompute` 对左右/上下尺寸做 sequential clamp（`layout.cc`），测试覆盖多分辨率越界断言（`test_desktop_layout`）。
  - 分辨率改变重算全部区域：`resize()` 触发 `recompute`，桌面层 display change / ConfigureNotify 路径调用 `layout_engine_.resize`（`desktop.cc`）。
  - 缺陷：`destroy_layout_containers` 只清内存 `window` 引用（`layout_[i].window = None`），不 `XDestroyWindow`，重建时可能残留 X 窗口；非测试路径（真实重建/display change）未走该函数，风险被限缩为局部。见 D-2。

### P0-C 中央应用容器

- 部分实现
  - 中央容器明确 X11 Window ID：`layout_[kCentralIndex]`（`desktop.cc`，XCreateWindow 得到）。
  - 应用窗口成为容器子窗口：`embed_application` 用 `ReparentEngine::attach` 重父化（`src/loom-x11/src/embedding.cc`），子窗口成为容器子窗口。
  - 容器尺寸变化同步应用：`sync_embedded_applications` 重父化/保持子窗口跟随容器（`desktop.cc`）。
  - MapNotify/UnmapNotify：主窗口 `handle_main_window_event` 处理并同步子容器（未单独处理容器子窗口自身的 MapNotify，属正常 X11 行为）。
  - DestroyNotify：主窗口 DestroyNotify 消费；embedded 子窗口生命周期用绑定观察（800ms 窗口）检测 DestroyNotify/WM_DELETE_WINDOW，关闭时 `detach` 回根（`desktop.cc` embed_application）。
  - 应用切换：`embed_application(label)` 按 label 启动进程（`execlp`）+ PID 匹配发现窗口 + 重父化，注册 policy；旧 target 在下次同步中识别为非子窗口后清理。
  - 键盘焦点：embed 时 `XSetInputFocus` 切换到嵌入客户端；主窗口全屏/非全屏时焦点切换逻辑（`desktop.cc`）。
  - 鼠标输入：未做显式的鼠标转发/输入路由（依赖 X11 父子几何与焦点天然转发）；本阶段标记 NOT VERIFIED（与审计文档既有结论一致）。
  - 应用异常退出后自动清理：存在缺陷。`embed_application` 的绑定观察只处理“嵌入期间窗口关闭”场景；进程崩溃/窗口被替换后，`embedded_targets_` 仍残留（失效 Window ID 未清理）。见 D-3。
  - 不允许残留失效 Window ID：不成立（见 D-3，待修复）。
  - 依赖检查：当前实现使用 PID 匹配（`WindowDiscoverer` 按 `_NET_WM_PID` + `is_viewable` 精确匹配）、事件驱动（超时兜底，非固定匹配第一个 xterm）、未使用固定窗口尺寸（reparent attach 按容器几何 resize）、未使用固定屏幕坐标（布局由引擎计算）。符合 P0-C 要求。

### P0-D Desktop Runtime Bootstrap

- 部分实现
  - 初始化顺序（代码内明确）：配置/日志 → 存储（EventStore/QuestionStore）→ 字体检查 → LoomDesktop（create_layout + init_graphics + embed_xterm）→ pump；依赖关系在类内/函数间隐式清晰，无循环。
  - 依赖关系：bootstrap 直接持有 EventStore/QuestionStore 与 LoomDesktop；LoomDesktop 依赖 x11/platform/graphics。
  - 关闭顺序：`~LoomDesktop` 先停 monitor 线程（join）→ `embedding_policy().cleanup_own()`（仅清理 Loom 自己启动的进程，不误杀）→ 关闭存储 → 返回退出码。
  - 统一事件分发：未真正接入 EventBus（桌面 pump 为原生 X11 `XNextEvent` 派发，不经过 EventBus）；EventBus 属 platform 层，本阶段未接入，标记为边界（见“存在缺陷”D-4 / 未实现）。
  - 统一错误处理：`SessionBootstrap::run` 用 try/catch，异常 → 关闭存储并返回 2；存储失败返回 2。
  - UI 线程不执行阻塞操作：`init_graphics` 在 pump 之前完成，monitor 扫描为独立后台线程，渲染为空闲单帧（`render_if_idle`）；bootstrap 的 pump 为事件循环。符合。
  - Brain 不直接执行业务任务 / Scheduler 不承担业务决策：本阶段 bootstrap 不创建 Brain/Task/Scheduler，不涉及（作为约束保持）。
  - Worker 与桌面 UI 生命周期隔离：本阶段无 Worker 进入 bootstrap，保持隔离（作为约束保持）。
  - 模型服务不可用时桌面正常运行：bootstrap 不依赖模型网关（`docs/validation/DEPENDENCIES.md` 既有结论）；模型失败不影响桌面启动（作为约束保持）。
  - 缺陷：未接入 EventBus/Object/Task/Scheduler/Integration 模块（对应审计 A-1 在 P0 阶段的范围边界，P0-D 只要求连接“桌面运行时相关”模块并明确生命周期；本阶段不强制全产品装配）。见 D-4。

### P0-E Graphics 和渲染

- 已实现
  - 统一坐标系统：各区域为 X11 区域窗口的本地坐标系，渲染器在本地坐标绘制（`renderer.cc` `draw_region`）。
  - 绘制区域与实际窗口尺寸一致：`cairo_xlib_surface_create` 按 `XGetWindowAttributes` 的 `width/height` 建 Cairo 表面（`renderer.cc` `ensure_surface`）。
  - 不出现 UI 被限制在左上角：五区域由 layout 引擎按窗口尺寸计算分布，主窗口占满实际屏幕（`desktop.cc`/`layout.cc`）。
  - 文字与图标显示：Cairo/Pango 绘制区域标题（中文标签，如“顶部/导航/应用工作区/上下文/时间轴”），中心区域绘制 SVG 图标（`renderer.cc`）。
  - 中文与 Unicode 保留：字体族显式设为 `Noto Sans CJK SC`（`renderer.cc` `setup_font`），Pango 负责 Unicode  shaping。
  - 渲染循环不阻塞事件循环：`pump_until_close` 仅在事件空闲时 `render_if_idle` 单帧并 10ms sleep；`render_frame` 返回耗时统计（`desktop.cc`、`renderer.cc`）。
  - 缺陷：DPI 未显式缩放（Cairo 表面按 X11 分辨率创建）；Clip 区域未显式实现（依赖 X11 区域窗口边界）；本阶段“继续使用现有 2D 渲染架构”，未引入新后端，符合 P0-E 约束。见“存在缺陷”D-5（轻微，可选优化）。

### P0-F 测试

- 已实现（保留既有测试 + 新增本阶段测试）
  - 主窗口创建：`test_desktop_integration.cc`（create_layout 后 5 容器 + 主窗口尺寸非零）。
  - 全屏状态：`test_desktop_integration.cc`（apply_fullscreen_mode 后 `active=true`）。
  - 窗口尺寸变化：`test_desktop_integration.cc`（region adjust + 容器同步）。
  - Layout 计算：`test_desktop_layout.cc`。
  - 多种分辨率：`test_desktop_layout.cc`（8 种分辨率含 100x100、400x200）。
  - 中央容器尺寸变化：`test_desktop_integration.cc`（adjust 后 central 变化）。
  - X11 reparent：`x11_reparent` ctest（reparent-test --launch xterm）。
  - 应用退出：`x11_reparent` ctest（reparent-test）。
  - Window Destroy：`test_desktop_integration.cc`（destroy_layout_containers 后容器 window=None、embedded targets 清空）。
  - Focus 切换：`x11_input_focus` ctest（xintest）。
  - Desktop Bootstrap 初始化/关闭：`test_desktop_bootstrap.cc`（run 后 state 目录创建、rc=0）。
  - 既有测试：全部保留，ctest 20/20 通过。
  - 说明：`x11_*` 测试在无 DISPLAY 环境走 wrapper skip（exit 0），本机仍判为通过；真实 X11 运行验收见 NOT VERIFIED。

## 2. 存在缺陷（D-1~D-5）

| 编号 | 缺陷 | 位置 | 影响 | 严重度 |
|---|---|---|---|---|
| D-1 | WM_CM 全屏未走 XCHI_BASE_REDIRECT，降级为几何 configure | `desktop.cc` `apply_fullscreen_mode`/`create_layout` | EWMH 客户端 shell 会话下全屏机制不精确（受构建无 XGetClientProperty 限制，降级合理但非“正确 EWMH”语义） | 中（环境受限，有降级路径） |
| D-2 | `destroy_layout_containers` 不销毁 X 容器窗口，仅清内存引用 | `desktop.cc` `destroy_layout_containers` | 重建/display change 路径若调用会残留 X 窗口；当前非主路径被限缩 | 低 |
| D-3 | embedded target 在应用异常退出/窗口被替换后残留，未清理，可能残留失效 Window ID | `desktop.cc` `embed_application`（绑定观察仅覆盖嵌入期间关闭）、`sync_embedded_applications`/`create_layout`/`destroy_layout_containers` | 残留失效 Window ID（P0-C req 10 不成立），潜在 X11 资源与重复同步风险 | 中 |
| D-4 | Desktop Bootstrap 未接入 EventBus/Object/Task/Scheduler/Brain/Integration 模块 | `bootstrap.cc` | 本阶段按“桌面运行时基础”范围未强制全产品装配；对应审计 A-1 属后续阶段 | 中（范围边界，非硬缺陷） |
| D-5 | DPI 未显式缩放、Clip 未显式实现 | `renderer.cc` | 高 DPI 下文字/布局可能不精确；本阶段约束为保持现有 2D 架构，属可选优化 | 低 |

## 3. 未实现 / 受限（NOT VERIFIED）

- 实际 X11 运行验收：本机无 DISPLAY、无 Xvfb、无 X11 服务端（仅 `startx`/`Xorg` 二进制与 `libX11/libXext`，无虚拟显示可启动）。运行验收项（窗口实际尺寸/全屏状态/五区域显示/中央 xterm 嵌入/分辨率变更/窗口尺寸同步/应用关闭清理/Emacs+mpv/UI 撕裂）全部 **NOT VERIFIED**，仅以构建 + 无头测试 + X11 工具测试（`x11_basic_window` 自测等）作为间接证据。
- 鼠标输入转发 / 键盘转发：未实现，标记 NOT VERIFIED（P0-C req 8）。
- WM_CM 全屏（XCHI_BASE_REDIRECT）：受构建头文件限制未实现，有降级路径。
- 多显示器热插拔 / 多 DPI 实测：NOT VERIFIED（环境单输出，见既有审计）。

## 4. 证据索引

- 审计范围代码：`src/loom-desktop/src/desktop.cc`、`src/loom-desktop/include/loom/desktop/desktop.h`、`src/loom-desktop/src/bootstrap.cc`、`src/loom-x11/src/{window,embedding,wm,display}.cc`、`src/loom-graphics/src/layout.cc`、`src/loom-graphics/src/renderer.cc`。
- 新增/改动测试：`tests/test_desktop_layout.cc`、`tests/test_desktop_bootstrap.cc`、`tests/test_desktop_integration.cc`、`tests/x11_wrapper.sh`、`tests/CMakeLists.txt`。
- 构建/测试：`build/`（make）、`ctest` 20/20。
- 运行验收：`docs/audit/PHASE1-DESKTOP-RESULT.md`（运行结果含 NOT VERIFIED 标注）。
