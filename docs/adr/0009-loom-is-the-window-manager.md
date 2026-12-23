# ADR-0009: Loom Is the Window Manager

Status: Accepted（2026-12-23）

日期：2026-12-23
关联决策：`docs/adr/0005-x11-window-discovery.md`、`docs/adr/0007-spatial-region-rendering.md`

## 1. 决策

1. Loom 是会话里的窗口管理器，不是嵌在另一个窗口管理器里的普通客户程序。
2. 启动后 Loom 在 root 上选择 `SubstructureRedirectMask`。若已被别的窗口
   管理器占用，Loom 记录错误并退出，不继续重父化。
3. Loom 处理 `MapRequest` 和 `ConfigureRequest`。
4. override-redirect 窗口（菜单、tooltip、输入法候选窗）保持原样，禁止
   `XReparentWindow`。
5. 自己启动并要放进中央容器的普通客户窗口，才重父化到中央 host。
6. 弹出层、对话框、transient 的行为先记录到兼容性说明，不假装已经兼容
   GIMP、LibreOffice、Firefox。

## 2. 最小实现范围

- 抢占 `SubstructureRedirectMask`。
- 处理 `MapRequest`：普通窗口和 override-redirect 窗口都按原样映射。
- 处理 `ConfigureRequest`：应用请求的几何；若与当前几何一致则忽略，避免
  自身配置请求形成循环。
- 重父化前检查 override-redirect；重父化后用 `XSync` 和 `XQueryTree`
  确认 parent 确实是中央 host。
- 退出时释放 SubstructureRedirect。

## 3. 非目标

- 不实现完整 EWMH 窗口管理器。
- 不实现 frame、装饰、工作区、任务栏、多桌面。
- 不保证 GIMP、LibreOffice、Firefox 的对话框和 transient 行为。

## 4. 兼容性说明

- xterm：基础嵌入已验证。
- Emacs：菜单、弹窗、输入法、剪贴板仍需真机验证。
- GIMP/LibreOffice/Firefox：对话框、transient、override-redirect 行为未验证。
- fcitx5 候选窗：未验证。
- 剪贴板、拖放、多屏热插拔：未验证。

