# TASK2 核心功能实施结果

日期：2026-12-19
分支：feature/p0-validation

## 功能状态总览

| 功能 | 原状态 | 修改内容 | 验证结果 | 剩余问题 |
|---|---|---|---|---|
| 命令交互 | PARTIAL（帮助/注册分离） | 统一 `command_specs()` 单一数据源，注册/帮助/补全共用 | `help` 列出全部命令 | 无 |
| Tab 补全 | MISSING | `completion_candidates_for()` + `apply_completion()`，支持命令/子命令/参数/对象/任务/应用/盒子/路径 | `ap`+Tab 显示候选并循环 | 候选排序按长度优先 |
| 上下文帮助 | MISSING | `?` 在行首/空格后触发 `open_help(topic)` | `app ?`、`timeline ?` 显示参数/子命令 | 无 |
| 命令历史 | MISSING | `command_history_` + Up/Down + `history_file_path()` + `save_profile()` 持久化 | 执行后 Up 召回；重启后恢复 | 无 |
| X11 应用嵌入 | DONE | 保持现有 reparent 逻辑 | xterm/vim 嵌入中央区 | 无 |
| 软件生命周期 | PARTIAL（仅内存） | `AppRun` 扩展字段 + `app.lifecycle` 事件 + `restore_app_runs()` + `poll_embedded_windows()` | 启动/关闭/重启恢复；同一进程多窗口各成区间 | 无 |
| 事件持久化 | DONE | 复用 EventStore | 事件写入 SQLite | 无 |
| 主时间线 | PARTIAL（4 固定泳道） | lane 0 主时间线，3px 粗线 | 截图粗主线 | 无 |
| 软件活动轨道 | PARTIAL（全部挤在应用泳道） | 每应用独立细轨道，真实 start/end 区间 | vim/ed 两条轨道 | 最多 8 条 |
| 3D 桌面交互 | DONE | 保持现有 3D/拾取/拖拽 | 真实 X11 鼠标注入验证旋转/缩放/平移/选择/拖动/关系 | 无 |
| 多显示器 | PARTIAL | `resize_main_for_display_change()` + `simulate_display_change()` 测试钩子 | 合成输出触发主窗口重排 | 真实多屏需硬件环境 |

## 修改文件清单

- `src/loom-desktop/include/loom/desktop/desktop.h`
  - `AppRun` 扩展 activity_id/pid/window_id/status/exit_reason/session_id
  - 新增 `session_id_`、补全/历史状态、`restore_app_runs()`、`close_app_run()`、`completion_candidates_for()`、`apply_completion()`、`command_names()`、`command_help_text()`、`app_runs()`
- `src/loom-desktop/src/desktop.cc`
  - 统一命令注册表 `command_specs()` / `CommandSpec` / `find_command_spec()` / `help_text()`
  - `set_task_services()` 按注册表注册命令
  - `handle_desktop_key()` 增加 Tab、`?`、Up/Down
  - `completion_candidates_for()` / `apply_completion()` / `show_completion_candidates()`
  - `embed_application()` 记录 `app.lifecycle` start
  - `close_embedded_applications()` / `sync_embedded_applications()` 记录 end
  - `restore_app_runs()` 启动恢复
  - `refresh_timeline_panel()` 多轨时间轴（主时间线 + 每应用轨道）
- `tests/test_app_lifecycle.cc`（新增）
- `tests/test_persist.cc`（新增：命令历史持久化 + 多显示器钩子）
- `tests/test_multiwin.cc` + `tests/multiwin.cc`（新增：窗口级多实例）
- `tests/CMakeLists.txt`
- `docs/audit/COMPREHENSIVE-IMPLEMENTATION-AUDIT.md`（新增）
- `docs/implementation/CORE-FEATURES-IMPLEMENTATION-RESULT.md`（新增）

## 关键函数说明

- `command_specs()`：唯一命令定义源，包含名称/描述/用法/子命令/参数/补全器。
- `completion_candidates_for(buffer)`：按当前命令上下文返回候选。
- `apply_completion(buffer)`：唯一匹配自动补全，多候选显示并循环。
- `restore_app_runs()`：从 `app.lifecycle` 事件重建活动区间，进程不存在标记 Crashed。
- `poll_embedded_windows()`：轮询同一 PID 的新顶层窗口，为每个窗口追加独立活动区间。
- `simulate_display_change()`：测试钩子，走与后台监控线程相同的重排路径。
- `refresh_timeline_panel()`：lane 0 主时间线 + 每应用独立轨道，统一时间坐标。

## 构建与测试

- 构建：`cd build && make loom-desktop -j$(nproc)` → 成功
- 测试：`DISPLAY=:99 ctest` → 29/29 通过
- 桌面启动：`DISPLAY=:99 LOOM_LOG_DIR=/tmp/loom-task2 ./build/tools/loom-desktop --close-after-ms 1800000`
- 截图：`/tmp/loom-task2/shot_*.png`

## 未完成事项

- 真实多显示器硬件环境下的端到端验证（当前用合成输出钩子验证重排路径）。
- Firefox/Chromium 未安装，Firefox 专属时间轴演示未验证。
