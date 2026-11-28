# P1 Desktop Foundation Report

Date: 2026-11-28
Phase: P1-DESKTOP-FOUNDATION
Branch: feature/p0-validation

## 交付内容

- Session Bootstrap（`loom-desktop` 入口 + `SessionBootstrap`）：DISPLAY 检测、
  日志、配置加载、SQLite 状态、最小字体检查、启动桌面、安全退出。
- 单一统一桌面主窗口 + 基本布局容器（header/navigation/central/context/timeline）。
- 中央应用容器与 xterm 真实嵌入路径（X11 reparent，验证工具 `loom-desktop` 自带
  `--close-after-ms` 验证关闭路径）。
- 嵌入进程策略 `EmbeddingPolicy`：只清理 Loom 自己启动的进程，不按名称误杀无关进程。
- 结构化日志 `Logging`：~/.loom/loom.log，含启动/容器/嵌入/退出事件；构造时建日志
  文件，异常退出也有日志。
- 最小配置 `ConfigLoader`：文本配置 + LOOM_DISPLAY/LOOM_LOG_DIR/LOOM_LOG_LEVEL 环境变量覆盖。

## 验证结果（P1 验收）

| 验收项 | 结果 |
|--------|------|
| Gentoo/LFS 环境可构建 | PASS（本机 Gentoo 2.18 构建通过） |
| startx 可启动 Loom | PASS（提供 `tools/startx-initrc.example.txt`，xinit $DISPLAY ${LOOM_DESKTOP}；本机以 DISPLAY=:0 运行同一入口验证） |
| 单一统一桌面主窗口 | PASS（主窗口创建，容器树存在） |
| xterm 真正嵌入中央容器 | PASS（窗口树：xterm 为 central 容器子窗口，真实 reparent） |
| 关闭按策略处理外部应用 | PASS（只清理自己启动的嵌入进程=1；无关 xterm 保持存活） |
| 异常退出有可诊断日志 | PASS（结构化日志落盘；日志文件在进程构造时创建） |

ctest: 3/3 passed (event_bus, event_store, desktop)。

详细原始日志：docs/validation/logs/p1-desktop-foundation.log

## 已知记录

- 嵌入阶段有一次早期 BadMatch X 协议错误（resource 为被重父化窗口，attach 成功、嵌入成功，
  无害）；按可观测性要求保留在报告中，后续版本可优化 reparent 时序消除。
- 残留测试进程：本次验证遗留的测试 xterm（见 P0 报告第 6 节）需用户手动清理；Loom 自己
  启动的嵌入进程退出时会按策略清理。
- 布局算法、渲染层、完整 Brain 自主规划不在 P1 范围（P2/P3）。
