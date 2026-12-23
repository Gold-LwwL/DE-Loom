# P11 Application Runtime 实施结果

日期：2026-12-22

## 1. 实施前问题

- `ApplicationAdapter` 只有抽象接口，没有真实注册和生命周期管理。
- Desktop 直接维护应用 PID/窗口，和 Application Runtime 脱节。
- Worker 可以直接调用 Desktop 私有操作，绕过应用管理体系。
- 关闭应用会关闭全部嵌入应用，不能按应用 ID 精确关闭。

## 2. 实际修改

- 新增 `ApplicationRegistry`，管理稳定应用 ID、名称、可执行文件、PID、窗口 ID、能力、状态、启动/停止时间和错误。
- 新增 `CallbackApplicationAdapter`、`X11ApplicationAdapter`、`ProcessApplicationAdapter`。
- Desktop 注册 xterm、terminal、vim、nano、emacs、htop、top、bash、sh、firefox、gimp。
- Desktop 嵌入应用后更新 Registry 状态和窗口/PID。
- `ApplicationActionWorker` 通过 `ApplicationRegistry::perform()` 调用应用操作。
- 新增 `close_embedded_application(application_id)`，按应用 ID 精确关闭。

## 3. 新增接口和类

- `ApplicationRegistry`
- `ApplicationRecord`
- `CallbackApplicationAdapter`
- `X11ApplicationAdapter`
- `ProcessApplicationAdapter`
- `LoomDesktop::close_embedded_application()`

## 4. 生命周期

```text
Registered -> Starting -> Running -> Focused/Unfocused/Minimized
                                      |
                                      v
                                   Stopping -> Stopped
                                      |
                                      v
                                    Crashed
```

## 5. 已完成

- 应用身份不再依赖 PID。
- 应用启动、关闭、状态、PID、窗口 ID 和能力可查询。
- X11 嵌入后 Registry 状态同步更新。
- ApplicationWorker 不再绕过应用管理体系。
- 支持按应用 ID 精确关闭。

## 6. 未完成

- 应用崩溃后的自动恢复策略尚未实现，只记录 `Crashed`。
- 应用恢复记录尚未用于自动重启。
- 多应用切换、焦点同步和异常退出依赖现有 E2E/生命周期测试，尚未覆盖所有真实应用。
- 输入法、剪贴板和拖放未纳入 Application Runtime 验证。

## 7. 测试证据

- `test_p0_runtime`：ApplicationRegistry 注册、启动、状态、停止和事件通过。
- `test_desktop_e2e`：真实 xterm 启动、嵌入、任务完成和关闭后状态 Stopped 通过。
- `test_app_lifecycle`、`test_crash`、`test_recovery`：通过。

