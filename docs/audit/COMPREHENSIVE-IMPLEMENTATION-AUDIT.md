# DE-Loom 全面实现审查报告（TASK2）

日期：2026-12-19
分支：feature/p0-validation
基线提交：cdaa2e9

状态定义：DONE / PARTIAL / DISCONNECTED / STUB / BROKEN / MISSING

## 1. 命令交互系统

| 功能 | 状态 | 源文件 | 类/函数 | 调用关系 | 测试 | 实际验证 | 尚存问题 |
|---|---|---|---|---|---|---|---|
| 统一命令注册 | DONE | src/loom-desktop/src/desktop.cc | `command_specs()`、`CommandSpec`、`set_task_services()` | `command_specs()` 同时驱动 `register_command`、`help_text`、Tab 补全 | test_app_lifecycle | F1 后 `help` 列出全部命令 | 无 |
| Tab 补全 | DONE | src/loom-desktop/src/desktop.cc | `completion_candidates_for()`、`apply_completion()`、`handle_desktop_key()` | 键盘 Tab → 候选计算 → 唯一匹配自动补全 / 多候选循环 | test_app_lifecycle（注册表） | `ap`+Tab 显示 `app/apps/approve`，再次 Tab 循环 | 候选排序按长度优先，非严格字典序 |
| 上下文帮助 `?` | DONE | src/loom-desktop/src/desktop.cc | `handle_desktop_key()`、`open_help()`、`help_text()` | `?` 在行首/空格后触发 → `open_help(topic)` | test_app_lifecycle | `app ?`、`timeline ?` 显示参数/子命令/示例 | 无 |
| 命令历史 | DONE | src/loom-desktop/src/desktop.cc | `handle_desktop_key()`、`command_history_`、`history_file_path()`、`save_profile()` | Enter 写入历史并持久化到 `command_history` 文件，`set_profile_path()` 启动时恢复 | test_persist | 重启后 Up 召回上一会话命令 | 无 |
| 命令执行真实功能 | DONE | src/loom-desktop/src/desktop.cc | `exec_command()`、`run_desktop_command()`、`OperationEngine` | 命令 → OperationEngine → 桌面操作 | test_desktop_e2e | `app`、`box`、`timeline`、`status` 均生效 | 无 |

## 2. 软件生命周期

| 功能 | 状态 | 源文件 | 类/函数 | 调用关系 | 测试 | 实际验证 | 尚存问题 |
|---|---|---|---|---|---|---|---|
| 生命周期数据模型 | DONE | src/loom-desktop/include/loom/desktop/desktop.h | `LoomDesktop::AppRun` | `app_runs_` 保存 activity_id/pid/window_id/start/end/status/exit_reason/session_id | test_app_lifecycle | 启动/关闭后字段完整 | 无 |
| 启动/退出采集 | DONE | src/loom-desktop/src/desktop.cc | `embed_application()`、`close_embedded_applications()`、`sync_embedded_applications()` | fork+PID 匹配窗口 → 记录 `app.lifecycle` start/end | test_app_lifecycle | xterm 启动/关闭均产生事件 | 无 |
| 异常退出识别 | DONE | src/loom-desktop/src/desktop.cc | `restore_app_runs()` | 启动时检查未闭合区间，进程不存在则标记 Crashed | test_app_lifecycle | 重启后历史区间恢复 | 无 |
| 持久化 | DONE | src/loom-desktop/src/desktop.cc | `record_event()`、`EventStore` | `app.lifecycle` 写入共享 EventStore | test_app_lifecycle | 重启后区间恢复 | 无 |
| 多实例/多窗口 | DONE | src/loom-desktop/src/desktop.cc | `embed_application()`、`poll_embedded_windows()` | 每次启动生成独立 activity_id；`poll_embedded_windows()` 轮询同一 PID 的新窗口并追加区间 | test_app_lifecycle、test_multiwin | 同一应用多次启动产生多个区间；同一进程两个窗口产生两个区间 | 无 |

## 3. 多轨时间轴

| 功能 | 状态 | 源文件 | 类/函数 | 调用关系 | 测试 | 实际验证 | 尚存问题 |
|---|---|---|---|---|---|---|---|
| 中央主时间线 | DONE | src/loom-desktop/src/desktop.cc | `refresh_timeline_panel()` | 事件/任务/配置事件绘制在 lane 0，线宽 3px | 手动验证 | 截图显示粗主线 | 无 |
| 软件独立轨道 | DONE | src/loom-desktop/src/desktop.cc | `refresh_timeline_panel()` | 每个应用标签一条细轨道（1.5px） | 手动验证 | vim/ed 两条轨道 | 最多显示 8 条，超出显示“+N 更多” |
| 真实生命周期区间 | DONE | src/loom-desktop/src/desktop.cc | `refresh_timeline_panel()` | `app_runs_` 的 start/end 映射到轨道 | test_app_lifecycle | 关闭后区间保留 | 无 |
| 统一时间坐标 | DONE | src/loom-desktop/src/desktop.cc | `time_to_norm()` | 所有轨道共用 `view_left`/`window_ms` | 手动验证 | 同一时刻横向位置一致 | 无 |
| 缩放/平移 | DONE | src/loom-desktop/src/desktop.cc | `timeline_zoom`、`timeline_pan`、`handle_spatial_event()` | 命令/滚轮/拖拽改变窗口 | 手动验证 | `timeline zoom in` 窗口 10→6 分钟 | 无 |
| 历史恢复 | DONE | src/loom-desktop/src/desktop.cc | `restore_app_runs()` | 启动时从 EventStore 重建 | test_app_lifecycle | 重启后 vim 区间仍在 | 无 |

## 4. 桌面与 3D

| 功能 | 状态 | 源文件 | 类/函数 | 调用关系 | 测试 | 实际验证 | 尚存问题 |
|---|---|---|---|---|---|---|---|
| 五区域布局 | DONE | src/loom-desktop/src/desktop.cc | `create_layout()`、`LayoutEngine` | header/navigation/central/context/timeline | test_desktop_layout | 截图五区域完整 | 无 |
| 3D 场景 | DONE | src/loom-graphics3d/src/renderer.cc | `SpatialRenderer` | 每个区域一个 GLX 面板 | test_graphics3d | 截图 3D 节点/网格可见；真实 X11 鼠标注入验证旋转/缩放/平移/选择/拖动/关系 | 无 |
| X11 应用嵌入 | DONE | src/loom-desktop/src/desktop.cc | `embed_application()`、`ReparentEngine` | fork → PID 匹配 → reparent 到中央容器 | test_desktop_e2e | xterm/vim 嵌入中央区 | 无 |
| 焦点边框 | DONE | src/loom-desktop/src/desktop.cc | `set_border_animated()` | 焦点在中央区时流动边框 | 手动验证 | 截图边框可见 | 无 |
| 多显示器 | PARTIAL | src/loom-desktop/src/desktop.cc、src/loom-graphics/src/monitors.cc | `resize_main_for_display_change()`、`simulate_display_change()`、`Monitors::detect_added/detect_removed` | 后台监控线程扫描 → `store_display_scan()` → UI 线程重排；测试钩子走同一路径 | test_persist | 合成输出触发主窗口重排 | 真实多屏硬件环境待验证 |

## 5. 系统模块打通

| 功能 | 状态 | 源文件 | 类/函数 | 调用关系 | 测试 | 实际验证 | 尚存问题 |
|---|---|---|---|---|---|---|---|
| EventBus/EventStore | DONE | src/loom-platform/src/event_store.cc | `EventStore::add_event/load_events` | 桌面/任务/调度统一写入 | test_event_store | 事件持久化 | 无 |
| Task/Scheduler | DONE | src/loom-task、src/loom-schedule | `TaskStore`、`Scheduler` | Brain 提案 → 授权 → 执行 → 完成 | test_desktop_e2e | 任务闭环 | 无 |
| ObjectStore | DONE | src/loom-object | `ObjectStore` | 扫描 → 导航/上下文/3D 节点 | test_object | 对象 190 个 | 无 |
| 循环依赖 | DONE | 全部 | — | 无循环依赖 | ctest | 编译通过 | 无 |

## 6. 结论

TASK2 的核心目标已落地：
- 命令系统：统一注册、Tab 补全、`?` 帮助、历史、真实执行。
- 生命周期：独立活动区间、启动/退出/崩溃、EventStore 持久化、重启恢复。
- 时间轴：中央主时间线 + 每应用独立轨道 + 真实区间 + 缩放/平移。
- 桌面：五区域、3D、X11 嵌入、焦点边框。

剩余问题：
- 真实多显示器硬件环境下的端到端验证（当前用合成输出钩子验证重排路径）。
- Firefox/Chromium 未安装，Firefox 专属时间轴演示未验证。
- 时间轴最多显示 8 条应用轨道。
