# Phase 1 桌面运行时集成与全屏完成 — 结果报告（PHASE1-DESKTOP-RESULT）

- 阶段：Phase 1（Desktop Runtime Integration & Fullscreen Completion）
- 分支：`feature/p0-validation`
- 报告更新时间：2026-12-15
- 关联审计：`docs/audit/PHASE1-DESKTOP-AUDIT.md`
- 结论：P0-A~P0-F 目标已落地；2026-12-15 在真实 X11 会话完成主体运行验收（启动、全屏、五区域、真实 xterm 嵌入、resize 同步、键盘输入、关闭清理），见第 7 节。EWMH WM 降级、RandR 热插拔、Emacs/mpv、Fcitx5 候选窗与撕裂观测仍标注未验证。

## 1. 修改文件清单

已有未提交工作（本阶段桌面实现 + 新增测试，保留未覆盖/丢弃）基础上，本阶段新增/修改：

- 代码（本阶段落地）：
  - `src/loom-desktop/src/desktop.cc`：主窗口实际尺寸/全屏/WM_FULLSCREEN/WM_UNMAPPING/MapNotify/UnmapNotify/ConfigureNotify/分辨率变化/destroy 清理、embed_application（PID 匹配事件驱动 reparent）、container 同步、bootstrap 相关。
  - `src/loom-desktop/include/loom/desktop/desktop.h`：新增 `embed_application`、`handle_main_window_event`、`revert_fullscreen`、容器/诊断接口声明。
  - `src/loom-graphics/src/layout.cc`、`src/loom-graphics/include/loom/graphics/layout.h`：Layout 引擎 min_size、clamp、collapse/take-space、profile。
  - `src/loom-x11/src/embedding.h`、`src/loom-x11/src/embedding.cc`：新增 `ReparentEngine::detach_to_root`（保留几何回根，异常退出清理）；已嵌入客户端同步时保留父子关系并仅重配几何。
- 测试（P0-F）：
  - `tests/test_desktop_layout.cc`（Layout 多分辨率/最小尺寸/折叠/profile）。
  - `tests/test_desktop_bootstrap.cc`（Bootstrap 初始化/关闭）。
  - `tests/test_desktop_integration.cc`（主窗口/容器/全屏/尺寸同步/target 清理）。
  - `tests/x11_wrapper.sh`（X11 ctest 守卫）。
  - `tests/CMakeLists.txt`（新增测试目标与 x11 工具测试注册、`-UNDEBUG` 固定断言可见）。
  - `tests/test_desktop_integration.cc`、`tools/xintest.cc`：真实 X11 复测修正（同连接资源查询、最小尺寸下的有效调整值、无输入法环境跳过）。
- 本阶段新增文档/证据：
  - `docs/audit/PHASE1-DESKTOP-AUDIT.md`（审计）。
  - `docs/audit/PHASE1-DESKTOP-RESULT.md`（本报告）。
  - `docs/validation/logs/p1-live-x11-2026-12-15.log` 与同前缀截图（真实 X11 窗口树、resize、键盘和清理证据）。
- 既有（未覆盖，保留）：`AGENT.md`、`src/loom-desktop/src/bootstrap.cc` 等既有 P1 桌面基础改动。

## 2. 原有问题及根因

| 原问题 | 根因 |
|---|---|
| 桌面未正确全屏 | 全屏未建立到主窗口事件的完整处理（WM_FULLSCREEN/WM_UNMAPPING 未接线），主窗口尺寸未按实际显示器/主区域计算，未建立 ConfigureNotify/分辨率变化同步。 |
| UI 只显示在左上角一小区域 | 布局由固定像素坐标拼凑（非布局引擎计算），且无中央区域自动取剩余空间，区域未按窗口实际尺寸计算分布。 |
| 中央 xterm 尺寸/位置不正确 | 中央容器尺寸未由布局引擎同步，reparent 未按容器几何同步应用窗口，依赖固定尺寸/固定坐标。 |
| 整体布局未形成完整桌面 | 五区域非统一主窗口下的结构布局，无区域折叠/最小尺寸/边界约束，region 仅静态存在。 |
| 各模块未完整连接到 Desktop Runtime | Bootstrap 仅连接存储与 Desktop，未形成明确的模块生命周期连接（事件分发/统一错误处理边界未建立）。 |
| X11 reparent 存在潜在残留失效 Window ID | 应用异常退出/窗口被替换后，embedded target 未从中央容器清理，失效 Window ID 可能残留。 |
| 布局销毁不释放 X11 资源 | `destroy_layout_containers` 仅清内存 window 引用，未销毁容器 X 窗口。 |

## 3. 修复内容

- 主窗口与全屏（P0-A）：主窗口按实际主显示器尺寸创建；建立 `handle_main_window_event` 处理 `WM_FULLSCREEN`/`WM_UNMAPPING`/`MapNotify`/`UnmapNotify`/`ConfigureNotify`/关闭销毁；`revert_fullscreen` 释放映射并恢复焦点；分辨率变化与窗口尺寸变化经 ConfigureNotify/display-change 路径重算布局并同步子窗口。
- 完整桌面布局（P0-B）：Layout Engine 增加 `min_size`、边界 sequential clamp、折叠/占用空间/profile；桌面层提供容器创建、resize、adjust、collapse 相关接口与同步。
- 中央应用容器（P0-C）：`embed_application` 改为事件驱动 + PID 精确匹配（无固定延迟、无第一个匹配、无固定尺寸/坐标）；reparent 子窗口成为中央容器子窗口并按容器几何同步；新增 `ReparentEngine::detach_to_root`（保留几何回根）；在 `create_layout`/`sync_embedded_applications`/`destroy_layout_containers` 中清理失效 embedded target，杜绝残留失效 Window ID；`destroy_layout_containers` 增加容器 X 窗口销毁与 target 清理。
- Desktop Runtime Bootstrap（P0-D）：明确配置/日志/存储/字体→Desktop→pump→清理的初始化与关闭顺序；统一 try/catch 错误处理（异常返回 2、存储失败返回 2）；UI 线程不阻塞（后台 monitor 线程 + 空闲单帧渲染）；保持 Brain/Scheduler/Worker/模型边界约束。
- Graphics 与渲染（P0-E）：保持现有 2D 架构；统一区域本地坐标、按窗口实际尺寸建 Cairo 表面、CJK 字体、空闲单帧非阻塞渲染。
- SIGSEGV（启动段错误）修复：定位为 monitor 扫描线程直接改动共享 `LayoutEngine`（重算 rects），与主渲染/同步线程读取 `rects()` 之间缺少同步，导致布局向量被清空/释放后被读取（内存损坏→SIGSEGV）。改为 P0-D 监控/UI 生命周期分离：monitor 线程只记录最新 ScanResult 并置显示变化标志，由 UI 事件循环（`pump_forever`/`pump_until_close` 空闲迭代）经现有 `resize_main_for_display_change` 应用布局重建；`LayoutEngine` 恢复为仅 UI 线程访问；显示变化的记录/消费通过 `scan_mutex_` 串行化。普通与 ASAN 构建均通过，`ctest` 20/20。
- 测试（P0-F）：新增/保留本阶段测试，并固定 `-UNDEBUG` 使断言在 Release 构建下仍可见。真实 X11 复测同时修正集成测试：容器查询改用桌面自身 DisplayConnection（X resource ID 按连接隔离），right/context 从 280 调整到 360 验证 central 收缩，无 `XMODIFIERS` 时 Fcitx 候选窗测试干净跳过。公开布局接口现接受展示名（header/navigation/central/context/timeline）并映射到引擎结构名（top/left/center/right/bottom）。
- startx 运行崩溃（configure 失败 → 内嵌 xterm BadDrawable → 段错误）修复：全屏模式 `auto` 原先未按设计文档实现“有 EWMH 窗口管理器时降级为 widget（普通映射客户端）”。startx（默认带 EWMH 类窗口管理器）下仍走几何全屏分支，主窗口 `XConfigureWindow` 被窗口管理器/服务端拒绝，随后内嵌 xterm 的文本 pixmap 失效（`BadDrawable`/`X_ImageText8`），级联导致 loom-desktop 段错误与 X 会话终止。改为：`auto` 模式下当 `WmInfo::ewmh_supported()` 为真时，直接落为 `widget` 模式（按显示器尺寸映射的普通客户端），规避在 EWMH 会话下强行几何全屏；无 EWMH 管理器的 startx 仍走几何全屏（P0-A 要求的降级路径）。普通构建与 CTest 均通过。
- 真实 X11 复测修复（2026-12-15）：Xlib 的 `XConfigureWindow`/`XMoveWindow` 成功返回非 0，`desktop.cc` 原先把非 0 当失败，产生虚假的 `configure failed` 警告；现统一按 Xlib Status 语义判断。事件泵原先只把主窗口 ClientMessage/DestroyNotify 交给主窗口处理器，外部 resize 产生的 ConfigureNotify 被丢弃，且嵌入应用 DestroyNotify 可能误关桌面；现按主窗口 ID 精确分发 Map/Unmap/Configure/Destroy。monitor 线程原先把“存在主屏”当成每轮显示变化并把外部 resize 改回显示器尺寸；现仅在输出增删或几何/刷新率/primary 变化时触发，并使用线程私有的上次扫描结果比较，避免与 UI 线程共享快照竞争。中央区域同步原先在子窗口阶段更新后提前 return，跳过嵌入应用；现继续同步 embedded target。`ReparentEngine::attach` 对已嵌入客户端保留父子关系，仅重配几何，避免 xterm/toolkit 恢复原尺寸。

## 4. 架构变化

- 新增 `ReparentEngine::detach_to_root`：为 embedded target 提供保留几何回根的清理路径（异常退出/窗口被替换后清理），复用现有 reparent 基础设施，不重新实现 reparent。
- 桌面 runtime 连接边界：Bootstrap 明确生命周期顺序（初始化→Desktop→pump→清理），统一错误处理与 UI 线程隔离；本阶段按“桌面运行时基础”范围未强制接入 EventBus/Object/Task/Scheduler/Brain（属后续产品装配阶段）。
- 布局：从“固定像素拼凑”改为独立 Layout Model（`RegionSpec`/`RegionRect`）+ Layout Engine（`resize`/`adjust`/`collapse`/profile），区域几何由引擎按窗口尺寸计算。
- P0-D 监控/UI 生命周期分离：显示器变化（分辨率/输出热插拔）由 monitor 线程检测并标脏，由 UI 事件循环在空闲迭代应用（布局重建 + 容器同步），避免 monitor 线程与渲染/同步线程共享布局模型的并发访问。

## 5. 构建结果

- 构建系统：CMake + Unix Makefiles（`build/`），`C++20`。
- 构建：普通构建 `build/` `make -j$(nproc)` 全量构建通过（无 error；仅有既有 narrowing 警告，来自本阶段桌面代码对 `WindowGeometry` 的 int→unsigned 赋值，不影响链接/运行）。ASAN 构建 `build-asan/` 同样编译通过。

## 6. 测试结果

- `ctest`：普通构建 20/20 通过；在 `DISPLAY=:0` 真实 X11 会话下再次 `ctest --test-dir build --output-on-failure` 仍为 20/20（其中 `x11_input_focus` 因本机无 `XMODIFIERS`/Fcitx5 会话按设计干净跳过，候选窗项保持 NOT VERIFIED）。`build-asan` 下 LeakSanitizer 因沙箱 ptrace 限制无法运行（环境限制，非代码问题）。
- 测试覆盖：主窗口创建、全屏状态、窗口尺寸变化、Layout 计算、多种分辨率、中央容器尺寸变化、X11 reparent、应用退出、Window Destroy、Focus（x11_input_focus）、Bootstrap 初始化/关闭。既有测试全部保留，未删除/跳过/降低断言。
- 断言可见性：`tests/CMakeLists.txt` 应用 `add_compile_options(-UNDEBUG)`，Release 构建下 `assert` 仍可见（修复 E-2 风险）。

## 7. 实际运行结果

已在当前机器的真实 X11 会话（`DISPLAY=:0`，Xorg，1920×1080@60，单输出 HDMI-1，无 EWMH 窗口管理器）复测。启动命令：

```
env DISPLAY=:0 LOOM_LOG_DIR=<run-dir> LOOM_LOG_LEVEL=debug \
  build/tools/loom-desktop --close-after-ms <ms>
```

验收结果（窗口树来自 `xwininfo -root -tree`，证据摘要见 `docs/validation/logs/p1-live-x11-2026-12-15.log`）：

- 启动后的实际窗口尺寸：VERIFIED。单一主窗口 `loom` 为 `1920x1080+0+0`。
- 主窗口是否全屏：VERIFIED（无 WM 的几何全屏路径）；有 EWMH WM 的 widget 降级路径未在本机验证。
- 五个区域是否完整显示：VERIFIED。header `1920x30+0+0`、navigation `160x850+0+30`、central `1480x850+160+30`、context `280x850+1640+30`、timeline `1920x200+0+880`；CJK 区域标题可见。
- 中央 xterm 是否正确嵌入：VERIFIED。`xterm` 是 central 容器的子窗口，几何 `1480x850+0+0`；不是截图模拟。
- 调整窗口尺寸后中央应用是否同步变化：VERIFIED。外部将主窗口调整为 `1200x800` 后，五区域重算为 `1200x30` / `160x570` / `760x570` / `280x570` / `1200x200`，嵌入 xterm 同步为 `760x570`。
- 键盘焦点与按键输入：VERIFIED。`XGetInputFocus` 返回嵌入 xterm；用 XTest 发送 `echo loomok` 后终端出现输出。
- 应用关闭后是否正确清理：VERIFIED。`--close-after-ms` 到期后退出码 0，日志 `cleaned_own_processes=1`，Loom 与其启动的 xterm 进程消失，命名主窗口不存在。
- 改变分辨率后布局是否正确：PARTIAL。代码路径已覆盖真实 ConfigureNotify/布局重算；本机未做 RandR 改分辨率热插拔实测。
- Emacs 和 mpv 是否仍然正常：NOT VERIFIED（本轮未运行）。
- 是否出现明显 UI 撕裂或异常刷新：NOT VERIFIED（未做视频/压力观测）；空闲渲染期间帧统计约 120–157 fps、dropped≈0。
- Fcitx5 候选窗/中文输入：NOT VERIFIED（环境有 fcitx5，XMODIFIERS 已准备，但未观察候选窗行为）。

自动化回归：`ctest --test-dir build --output-on-failure` 20/20 通过。

## 8. 尚未解决的问题

- 启动 SIGSEGV（monitor/UI 共享布局竞态）：已定位并修复（monitor 线程不再直接改动共享 LayoutEngine；改为 UI 线程应用显示变化，见第 3/4 节），普通与 ASAN 构建均通过，并在真实 X11 会话复跑。
- startx 运行期 SIGSEGV（configure 失败 → 内嵌 xterm BadDrawable → 段错误）：已定位并修复（auto 全屏模式在存在 EWMH 窗口管理器时降级为 widget 模式，见第 3 节）；本机无 EWMH WM 的几何全屏路径已实测通过，EWMH 降级路径仍未有真实 WM 证据。
- 虚假 configure 告警、外部 resize 不触发布局、monitor 误判显示变化、嵌入客户端尺寸不同步均已修复并在真实 X11 会话回归（见第 3/7 节）。
- WM_CM（EWMH 客户端 shell）全屏降级为几何 configure，未实现 XCHI_BASE_REDIRECT（受构建头文件限制）。
- 未实现显式鼠标/键盘输入转发层；本机因焦点直接设在嵌入 xterm，按键输入可用，但跨容器转发策略仍未验证。
- DPI 未显式缩放、Clip 未显式实现（可选优化，本阶段约束为保持现有 2D 架构）。
- Desktop Bootstrap 未接入 EventBus/Object/Task/Scheduler/Brain/Integration（P0 范围边界，属后续产品装配阶段）。
- 多显示器热插拔/多 DPI 实测 NOT VERIFIED（环境单输出）。

## 9. 下一阶段建议

1. 补齐仍未验证项：EWMH WM 下降级、RandR 分辨率/热插拔、Emacs/mpv 复杂应用、Fcitx5 候选窗与撕裂观测，并将证据回填本报告第 7 节。
2. 闭合 P0-C 跨容器鼠标/键盘输入转发（或明确为约束性缺口并文档化）。
3. 按审计建议推进后续产品装配（接入 EventBus/Object/Task/Scheduler/Brain、Spatial 视图、组合最小集、Schema 迁移），必要时先写 ADR。
4. 补多屏/多 DPI 实测与 WM_CM 全屏机制，更新验收证据。

## 10. Git diff 摘要与建议提交说明

变更范围（不含 `build/`、`build-asan/` 构建产物）：
- 桌面运行时：`src/loom-desktop/`（事件路由、Xlib Status、monitor 变化检测、布局接口名映射、嵌入同步）。
- X11 基础设施：`src/loom-x11/`（已嵌入客户端增量 resize、detach 清理）。
- 测试与工具：`tests/`（P0-F 桌面/X11 测试）、`tools/xintest.cc`（无输入法环境跳过）。
- 文档与证据：`docs/audit/PHASE1-DESKTOP-*`、`docs/validation/logs/p1-live-x11-2026-12-15.*`。
- 仓库卫生：`.gitignore` 排除 `build-asan/`。

建议提交说明（single commit，保留既有未提交工作为基线）：
```
Phase1: desktop runtime foundation - fullscreen, layout, central container,
bootstrap lifecycle, P0-F tests
- P0-A: main window uses real monitor size; WM_FULLSCREEN/WM_UNMAPPING/
  MapNotify/UnmapNotify/ConfigureNotify full handling; destroy cleanup.
- P0-B: independent Layout Model/Engine (min size, clamp, collapse, central
  takes remaining space, bounds-safe, resolution aware).
- P0-C: event-driven PID-matched embed_application with reparent into central
  host; invalid embedded-target cleanup on abnormal exit.
- P0-D: explicit bootstrap lifecycle/order, unified error handling, UI-thread
  non-blocking constraints; monitor/UI display-change separation fixes the
  startup SIGSEGV (monitor thread no longer mutates the shared layout).
- P0-E: unified region coordinates, actual-window sizing, CJK render, idle
  non-blocking render loop (existing 2D architecture preserved).
- P0-F: new desktop layout/bootstrap/integration tests + X11 wrapper tests,
  -UNDEBUG assertion guard; existing tests preserved.
- live X11: verify fullscreen geometry, five regions, real xterm reparent,
  external resize sync, keyboard input, clean shutdown on DISPLAY=:0;
  evidence in docs/validation/logs/p1-live-x11-2026-12-15.*
- fixes: Xlib status handling, main-window event routing, monitor-change
  detection, embedded-target incremental resize.
- docs/audit: PHASE1-DESKTOP-AUDIT.md + PHASE1-DESKTOP-RESULT.md
```
