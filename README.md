# Loom

Loom 是一个面向 Linux 的独立 Desktop
Environment（DE）项目。它以统一桌面空间、对象模型、时间轴、任务系统和全局监督核心为基础，保留现有应用与原生文件格式，不试图重造所有软件。

项目名称 Loom 为暂定名称，允许未来更改。

## 当前目标

-   第一阶段支持 Gentoo Linux 与 LFS。
-   第一阶段使用 X11；不以 Wayland 为首发目标。
-   核心使用 C++20，必要底层模块可使用 C、NASM。
-   使用 CMake 构建；不依赖 Python 服务或 systemd。
-   以 `startx` 启动，不绑定特定 Display Manager。
-   桌面采用一个统一主窗口、一主多从显示模型。
-   中央工作区域真正嵌入外部 X11 应用窗口。
-   引入 Loom
    Brain：负责全局观察、协调、任务发布、模型咨询、用户交互和持续巡检；不执行具体业务任务。
-   不改变用户文件的原生格式和语义。

## P9-P11 运行时闭环

当前分支已完成 Runtime EventBus、WorkerRegistry 和 Application Runtime
第一轮闭环：

-   `ApplicationRuntime` 统一持有 `EventBus`，`EventStore` 和
    `StateCollector` 接入同一事件源。
-   `Brain::state_snapshot()` 可查询应用、任务、Worker、对象、显示器和
    桌面状态。
-   `WorkerRegistry` 按 `object_lookup`、`application_action`、
    `command_execution`、`document_operation` 分发任务。
-   `ApplicationRegistry` 管理应用身份、能力、PID、窗口 ID 和生命周期；
    应用操作不再绕过应用管理体系。
-   真实 X11 E2E 已验证“打开终端应用”从 Brain 到 xterm 嵌入的完整链路。

详细结果见：

-   `docs/implementation/P9-RUNTIME-EVENTBUS-RESULT.md`
-   `docs/implementation/P10-WORKER-REGISTRY-RESULT.md`
-   `docs/implementation/P11-APPLICATION-RUNTIME-RESULT.md`
-   `docs/validation/P9-P11-INTEGRATION-REPORT.md`

## P1.1 Window Manager 与 Application Host

-   新增独立 `WindowManager`：持有 root `SubstructureRedirect`、`WM_Sn`
    selection、窗口注册表、焦点管理和基础 ICCCM/EWMH 属性。
-   新增 `ApplicationHost`：管理多个应用实例的嵌入、切换、隐藏、恢复、
    尺寸同步和关闭请求。
-   Desktop 在 standalone 模式下初始化 WM；已有 WM 时明确报错，不再静默
    降级为不完整 Widget 模式。
-   应用窗口按类型区分主窗口、Dialog、Transient 和 override-redirect，
    避免把菜单、Tooltip 等辅助窗口错误嵌入中央区域。
-   WM 退出时把仍存在的外部窗口恢复到 root，并释放 selection 和 EWMH
    属性。

详细验收见 `docs/implementation/P1.1-WM-APPLICATION-HOST-RESULT.md`。

## 重要原则

1.  **先验证，再实现。** X11
    重父化、复合、同步、多屏、输入法等风险必须先做 P0 技术验证。
2.  **分阶段交付。** 每个阶段都必须可编译、可运行、可测试。
3.  **不伪造完成。** 不得用静态截图、模拟状态或硬编码数据冒充真实功能。
4.  **原生格式优先。** Shell 仍是 Shell，C++ 仍是 C++，iptables 仍是
    iptables。
5.  **执行与决策分离。** Brain 决定和协调；Scheduler 分配资源；Worker
    执行。
6.  **故障隔离。** Brain 或桌面 UI 崩溃不能无条件杀死已运行的外部任务。
7.  **可观测性。** 每个模块应提供状态、事件、错误和诊断信息。

## 文档导航

-   `CLAUDE.md`：Claude Code 项目级执行纪律。
-   `docs/01-VISION.md`：愿景、范围与非目标。
-   `docs/02-ARCHITECTURE.md`：总体架构和模块边界。
-   `docs/03-BRAIN.md`：Loom Brain 详细设计。
-   `docs/04-DESKTOP-AND-GRAPHICS.md`：桌面、渲染、布局与多屏。
-   `docs/05-X11-APPLICATION-EMBEDDING.md`：X11 外部应用真正嵌入。
-   `docs/06-INTERACTION.md`：统一交互、命令和输入法。
-   `docs/07-OBJECT-MODEL.md`：对象发现、Box、标签与资源。
-   `docs/08-TEMPORAL-AND-COMPOSITION.md`：时间模型、工作流与结构组合。
-   `docs/09-TASK-AND-SCHEDULER.md`：任务生命周期和生产调度。
-   `docs/10-EDITOR-AND-NATIVE-FORMATS.md`：编辑器与原生文件格式。
-   `docs/11-APPLICATION-INTEGRATION.md`：应用适配器。
-   `docs/12-PERSISTENCE.md`：Git、SQLite、事件和恢复。
-   `docs/13-PLATFORM-AND-BUILD.md`：平台、依赖与构建。
-   `docs/14-SECURITY-AND-RECOVERY.md`：权限、安全和故障恢复。
-   `tasks/`：分阶段实施任务和验收标准。

## 手册

项目内置 Markdown 手册，源文件位于 `manual/`。桌面中按 `F1` 输入
`manual` 即可在中央区域阅读，`PageUp` / `PageDown` 翻页，`Esc` 关闭。

生成 HTML 手册：

```bash
./build/tools/loom-manual-cli build manual build/manual-html
```

输出 `index.html`、每章独立页面、单页合订本 `manual.html` 和 `style.css`。

## 开发入口

默认工作分支是 `feature/p0-validation`。当前目标是把 Loom 收成一条可重复
演示的 X11 会话：Loom 自己是窗口管理器，真实嵌入外部应用，并把协议错误
修到可验证。不要继续铺新模块，也不要把未验证项写成完成。

## 真机状态

| 能力 | 已在真机验证 | 只在单元测试里 | 未验证 |
|---|---|---|---|
| xterm 重父化 | x |  |  |
| Emacs 重父化 |  |  | x |
| mpv 重父化 |  |  | x |
| GIMP/LibreOffice/Firefox |  |  | x |
| fcitx5 候选窗 |  |  | x |
| 多屏热插拔 |  |  | x |
| 剪贴板 |  |  | x |
| 拖放 |  |  | x |
| 崩溃后自动拉起应用 |  |  | x |
| GLX 面板 |  | x |  |

真机验证命令见 `docs/adr/0009-loom-is-the-window-manager.md` 和
`docs/05-X11-APPLICATION-EMBEDDING.md`。
