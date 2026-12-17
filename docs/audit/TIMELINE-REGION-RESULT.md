# 时间轴区域与三维桌面验收结果（TIMELINE-REGION-RESULT）

- 日期：2026-12-16
- 关联决策：`docs/adr/0008-timeline-region-view.md`、`docs/adr/0007-spatial-region-rendering.md`
- 环境：自管 `X :0`（Xorg 1.21.1.x、Mesa 26.3.1、Intel UHD Graphics 730、1920x1080@60）
- 结论：五个区域均呈现三维视觉内容；timeline 区域接入真实事件存储并实时刷新。
  `DISPLAY=:0` 下 `ctest` 20/20 通过。

## 1. 运行与窗口树证据

单实例 `build/tools/loom-desktop`（由自管 X 会话托管），`xwininfo -root -tree`：

```text
0x400001 "loom": 1920x1080+0+0
  0x400006 timeline   1920x200+0+880
    0x400020 "时间轴"   1918x198+0+0
  0x400005 context    280x850+1640+30
    0x40001a "上下文"   278x848+0+0
  0x400004 central    1480x850+160+30
    0x100000c "xterm"   1222x770+12+34   # 真实 reparent 客户端
    0x400014 "应用工作区" 1478x848+0+0
  0x400003 navigation 160x850+0+30
    0x40000e "导航"     158x848+0+0
  0x400002 header     1920x30+0+0
    0x400008 "状态"     1918x28+0+0
```

- 五个区域各有独立 GLX 子窗口；central 的 xterm 仍为真实 X11 reparent。
- 整屏截图：`docs/validation/logs/timeline-desktop-2026-12-16.png`
- header 状态带特写：`docs/validation/logs/header-strip-2026-12-16.png`
- 时间轴面板截图：`docs/validation/logs/timeline-panel-2026-12-16.png`

## 2. 三维区域效果

- navigation / context / timeline：透视立方体、地面网格与连接线清晰可辨。
- central：真实 xterm 占据主区域，四周保留 GLX 三维背景边缘（右侧可见）。
- header：原为 30px 窄带、节点超出垂直视场导致几乎不可见；调整相机为平视横向构图
  并改为扁平状态块后，顶部可见彩色三维状态带与网格。

## 3. 时间轴行为

- 数据源：bootstrap 持有的 SQLite `EventStore`；启动时写入真实事件
  `loom.desktop.started`。HUD 事件计数在运行期间增长（4 → 8），确认 UI 线程
  每 500ms 刷新读取生效。
- HUD 文案：`时间轴 · 实时 · 窗口 600s · 事件 N`；游标/now 标线位于最新事件处。
- 交互（ADR-0008）：时间轴面板内滚轮缩放（5s–24h）、拖拽平移、单击事件显示摘要、
  `R`/`H` 回放/实时切换、`+`/`-` 缩放。

## 4. 测试与回归

- `DISPLAY=:0 ctest --test-dir build`：`100% tests passed, 0 tests failed out of 20`。
- 构建零错误；离线无显示 ctest 同样 20/20。

## 5. 限制与非目标

- 交互路径已接入事件泵，但未使用外部指针注入工具逐项驱动验证。
- 快照比较、按对象过滤、Sandbox 状态等仍是 docs/08 的后续项。
- 本轮为无 WM 的自管 X 会话；EWMH WM 下降级路径未复测。

## 6. 区域内容接入复核（2026-12-16 10:30）

- 数据源：bootstrap 额外打开 `~/.loom/state/loom-objects.db`、`loom-tasks.db`，
  桌面通过 `set_content_stores()` 读取；启动时对 `LOOM_SCAN_ROOT`（默认 `<cwd>/src`）
  做有界扫描（4000 条上限），实测扫描到 188 个对象。
- 导航面板：对象节点竖向排布，HUD `导航 · 对象 24/188 <name>`；选中对象橙色线框高亮。
- 上下文面板：选中对象属性 HUD（类型/名称/大小），中心选中节点 + 同来源环绕节点。
- 中央面板：真实 xterm 之外的 GLX 背景改为“应用节点 + 对象环绕”的三维工作空间。
- header：HUD 实时时钟与对象/任务计数；`F1` 显示快捷键帮助。
- 时间轴：事件柱之外新增任务车道（z=0.75，状态映射颜色/高度）；HUD 形如
  `时间轴 · 实时 · 窗口 600s · 事件 10 · 任务 2`。
- 快捷键实测（`tools/keyinject` + XTest）：`F2` 选择下一对象（导航高亮、上下文出现
  `directory · loom-editor · 4096B`）、`F1` 帮助、`F3` 回放切换（HUD 显示“回放”）、
  `F4` 重新扫描（日志 `rescan /media/DE-loom/Loom/src: objects=188`）。
- 修复：`Scene::select_node_by_id` 对命名节点（非数字 id）调用 `std::stoi` 导致
  `bootstrap exception: stoi` 崩溃；现已容错处理。
- 回归：修复后 `DISPLAY=:0 ctest` → `100% tests passed, 0 tests failed out of 20`。
- 证据：`docs/validation/logs/timeline-desktop-live-2026-12-16.png`、
  `docs/validation/logs/header-shortcuts-2026-12-16.png`。

## 7. 常驻桌面命令模式与配置重载（2026-12-16 11:40）

- 目标：桌面保持常驻，不因内容刷新/样式调整而退出；通过快捷键调用内置命令。
- 入口：`F1` 进入命令模式（root `XGrabKeyboard`），顶部 header 直接显示输入行；
  `Return` 执行、`Esc` 取消、`Backspace` 删除字符。
- 内置命令：`reload`（重扫对象并重建导航/上下文/中央/时间轴）、
  `style dark|neon|paper`、`speed off|slow|normal|fast`、`scan [路径]`、
  `status`、`help`。
- 持久化：默认写入 `~/.loom/profile.conf`（`theme` / `speed` / `scan_root`）；
  bootstrap 启动时先应用该文件，因此重启 startx 后样式、速度和扫描根都会恢复。
  实测命令后文件为 `theme=neon`、`speed=fast`、`scan_root=/media/DE-loom/Loom/src`，
  重启 X 后仍为 neon 主题。
- 默认扫描根不再依赖易失的 cwd：优先 `LOOM_SCAN_ROOT`，其次 profile `scan_root`，
  否则从 `/proc/self/exe` 推导 `<project>/src`，最后才回退 `<cwd>/src`。这修复了
  startx cwd 为 `/tmp` 时误扫 `/tmp` 的问题。
- 实机证据：`command-style-neon-ok-2026-12-16.png`（顶部反馈“样式已应用: neon”）、
  `profile-restored-2026-12-16.png`（重启后恢复 neon）；日志确认
  `command: style neon`、`command: reload`、`command: speed fast`。
- 回归：真实 X 会话下 `DISPLAY=:0 ctest --test-dir build` →
  `100% tests passed, 0 tests failed out of 20`。
