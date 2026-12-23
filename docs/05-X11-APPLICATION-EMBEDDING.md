# 05 --- X11 External Application Embedding

## 1. 决策

中央工作区域采用真正嵌入（X11 reparenting）作为目标。外部应用窗口成为
Loom 中央应用容器的子窗口，而不是通过截图或纹理复制伪装成嵌入。

## 2. 目标行为

-   Loom 创建中央应用容器窗口。
-   应用启动后识别其顶层窗口。
-   将目标窗口重父化到中央容器。
-   根据容器尺寸调整应用窗口。
-   管理焦点、键盘输入、鼠标输入、窗口映射和销毁。
-   支持应用切换、后台运行、脱离容器、重新嵌入。
-   对话框、菜单、工具提示和子窗口应有合理定位和焦点行为。

## 3. X11 协议与扩展

需研究并按需使用： - Xlib 或 XCB。 - ICCCM。 - EWMH。 - XInput2。 -
XRandR。 - XComposite / XDamage / Present / DRI3（按实际渲染路径）。 -
XIM，以及 Fcitx5 对应集成。 - XFixes（如有需要）。

不要只依据协议文档推断兼容性；必须在真实应用和目标驱动上测试。

## 4. 嵌入适配层

建议接口概念： - `discover_windows()` -
`identify_application(window_id)` - `attach(window_id, host_window)` -
`detach(window_id)` - `resize(window_id, geometry)` -
`focus(window_id)` - `minimize_or_unmap(window_id)` -
`query_state(window_id)` - `handle_destroy(window_id)`

所有 X11 资源应有 RAII 管理和异常清理。窗口 ID
可能失效，调用前后都需校验错误。

## 5. 兼容性测试矩阵

至少测试： - xterm：基础嵌入、焦点、调整大小。 -
Emacs：菜单、弹窗、输入法、剪贴板。 -
Firefox/Chromium：多进程、菜单、视频、全屏。 -
GIMP：工具面板、对话框、浮动窗口。 -
LibreOffice：文档窗口、文件对话框、菜单。 - OpenGL 应用：独立 GL
上下文和交换链。 - 视频播放器：视频输出、同步、全屏。 - 应用自建
override-redirect 窗口和 transient dialogs。

## 6. 风险与降级

不同应用可能依赖独立顶层窗口、窗口管理器提示或特殊扩展。若某个应用不能可靠嵌入： -
不得假装嵌入成功。 - 记录具体失败条件。 -
可提供受控的独立窗口兼容模式。 -
保持中央区域的嵌入设计不被单个应用问题绑死。 -
不得未经用户确认切换为截图式伪嵌入。

## 7. P0 验收

- xterm 启动并嵌入中央区域。
- 窗口尺寸随中央区域同步。
- 应用关闭后窗口和进程释放。
- 桌面退出时只清理 Loom 自己启动的进程。

## 8. P11 Application Runtime 集成

应用嵌入不再只由 Desktop 私有状态维护：

- `ApplicationRegistry` 保存稳定应用 ID、PID、X11 Window ID、能力和状态。
- `X11ApplicationAdapter` 把启动、关闭和状态查询转发到 Desktop 的 X11
  嵌入回调。
- `ApplicationActionWorker` 通过 `ApplicationRegistry::perform()` 调用
  应用操作。
- `LoomDesktop::close_embedded_application(application_id)` 支持按应用 ID
  精确关闭，不会误关其他嵌入应用。

当前已注册：xterm、terminal、vim、nano、emacs、htop、top、bash、sh、
firefox、gimp。未安装的应用在启动时会返回明确失败，不会伪装成功。

必须提供可运行原型和测试报告： - 重父化前后窗口树证据。 -
焦点、键盘、鼠标和尺寸变化结果。 - 菜单、弹窗、对话框行为。 - 至少
xterm、Emacs、一个复杂 GUI 应用测试。 - NVIDIA 与 Intel
可用测试环境分别记录。 - 视频/滚动场景的撕裂和帧同步观察。

若目标应用存在系统性不兼容，必须先提交架构决策，不得悄悄更换实现路线。
