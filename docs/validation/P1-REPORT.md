# P1 Desktop Foundation Report

Date: 2026-11-30
Phase: P1-DESKTOP-FOUNDATION

## 验收证据

- `loom-desktop --close-after-ms 10000` 端到端运行通过（rc=124 来自 timeout，非错误）。
- 单一主窗口创建成功。
- 5 个布局容器：header 800x30、navigation 160x370、central 360x370、context 280x370、timeline 800x200。
- xterm 真正嵌入 central container（id=0xe0000c）。
- 退出时 cleaned_own_processes=1，不误杀无关进程。
- 诊断日志：`~/.loom/loom.log` 含完整启动/嵌入/关闭序列。
- 输入法环境准备：fcitx5 + XMODIFIERS/GTK_IM_MODULE/QT_IM_MODULE。
- 帧统计：968 frames，avg 239us，fps~=69.73，dropped=0。
- ctest desktop: PASSED 0.06s。

## 日志

- `docs/validation/logs/p1-desktop.log`
- `~/.loom/loom.log`

## GLX Context Fix (P1.4 / fifth stage)

- Fixed `query_glx_event()` so VSync capability queries request the exact
  GLX GLXSYNC / GLX syncs capability event rather than always returning the
  GLX_EXTENSIONS list; capability detection no longer unconditionally reports
  supported.
- Fixed `GLContext::resize()` so recreating a resized GLX context refreshes
  depth-buffer/double-buffer/VSync capability flags, GL version/renderer
  diagnostics, and keeps the GLX context state consistent after rebind.
- Validation: `src/loom-graphics3d` builds cleanly; `test_graphics3d` passes;
  full `ctest` passes 14/14.
