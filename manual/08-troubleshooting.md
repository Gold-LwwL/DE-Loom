# 常见问题

## F1 没有反应

确认桌面主窗口获得焦点，且没有其他程序抢占 `F1`。命令模式需要键盘抓取成功；如果抓取失败，日志会记录 `command mode keyboard grab failed`。

## 中央区域没有内容

- 如果嵌入了应用但中央区域是空的，先执行 `app close`，再重新执行 `app[vim]`。
- 如果中央区域显示的是三维场景，按 `F1` 输入 `status`，确认 HUD 字号和命令输出正常。
- 长输出没有翻页时，使用 `PageUp` / `PageDown`。

## vim 无法输入 `:`

确认焦点在中央应用上。命令模式会接管键盘，退出命令模式（`Esc`）后键盘才会交还给 vim。GUI vim 直接启动，不经过 `xterm`。

## emacs 不是全屏

使用 `app[emacs]` 直接启动 GUI emacs。`central full` 让嵌入应用占满中央区域；`central half` 会保留边距。

## 应用启动参数不生效

一次性参数写在命令里：

```text
app[vim] -v file.c
```

持久参数用 `args` 设置：

```text
app[vim] args -R
app[vim] args clear
```

## 环境变量不生效

```text
app[emacs] env KEY=VALUE
app[emacs] env
```

`env` 会列出应用级、盒子级和继承级的环境变量，方便确认最终值。

## 时间轴没有事件

时间轴只显示事件存储中的真实数据。启动应用、切换任务状态、修改配置都会写入事件。可以执行 `events` 查看最近事件，`F4` 刷新时间轴。

## 手册加载失败

确认 `manual/` 目录存在，或者设置环境变量 `LOOM_MANUAL_DIR` 指向手册目录。生成 HTML 时也可以显式传入目录：

```text
loom-manual-cli build /path/to/manual /path/to/out
```
