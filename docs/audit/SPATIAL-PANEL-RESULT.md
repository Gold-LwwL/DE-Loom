# 五区域三维视觉层验收结果（SPATIAL-PANEL-RESULT）

- 日期：2026-12-15
- 关联决策：`docs/adr/0007-spatial-region-rendering.md`
- 环境：Xorg 1.21.1.26、Mesa 26.3.1、Intel UHD Graphics 730、1920x1080@60、单输出 HDMI-1
- 结论：五个布局区域内均有真实 GLX/OpenGL 透视内容；中央区域仍保持真实 X11 reparent 嵌入 xterm。`DISPLAY=:0` 下 `ctest` 20/20 通过。

## 1. 真实 X11 窗口树证据

启动命令：

```text
XAUTHORITY=<session-auth> DISPLAY=:0 build/tools/loom-desktop --close-after-ms 6000
```

`xwininfo -root -tree` 摘要（2026-12-15 21:35）：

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

- 五个区域各有一个独立 GLX 子窗口；区域名称由 Cairo/Pango 栅格化后以 OpenGL HUD 纹理绘制。
- 中央 xterm 是 central 容器的真实子窗口，几何为 `1222x770+12+34`，不是截图贴图。
- 截图：`docs/validation/logs/spatial-panels-2026-12-15.png`（导航/上下文/时间轴可见透视立方体、地面网格与连接线；中央应用窗口周围可见三维背景边缘）。

## 1.1 复核（2026-12-15 21:44，单实例干净会话）

- 清理历史叠加实例后启动唯一 `build/tools/loom-desktop`（PID 3423890）；
  `xwininfo -root -tree` 仅见一个 `loom` 主窗口与五个区域 GLX 子窗口，central 下 xterm 仍为真实 reparent 子窗口（`1222x770+12+34`）。
- 桌面截图：`docs/validation/logs/spatial-panels-live-2026-12-15.png`。
  导航（左）、上下文（右）、时间轴（下）三维内容清晰；central 以真实 xterm 为主，
  四周保留 GLX 三维背景边缘；header（30px）为窄状态带，三维表达较弱。
- 回归：`XAUTHORITY=<session-auth> DISPLAY=:0 ctest --test-dir build` → `100% tests passed, 0 tests failed out of 20`。

## 2. 运行结果

- 五面板初始化：`spatial panels: 5/5 active`；GL 渲染器为 Mesa Intel UHD Graphics 730。
- 渲染帧率约 120–160 fps（Cairo 底图统计），退出码 0，日志 `clean exit`、`cleaned_own_processes=1`。
- 未观察到 BadDrawable/BadMatch 等 GLX/GL X error。
- 回归：`XAUTHORITY=... DISPLAY=:0 ctest --test-dir build --output-on-failure` → `100% tests passed, 0 tests failed out of 20`。

## 3. 边界与回退

- `LOOM_SPATIAL=0` 或 `off` 可关闭三维层，回到现有 Cairo 区域渲染。
- 单个面板 GLX 初始化失败只禁用该面板并记录 `last_init_error`，不阻塞桌面事件循环。
- 三维渲染只在 UI/事件线程执行；布局变化由既有 LayoutEngine 驱动并同步面板几何。

## 4. 尚未验证/非目标

- 本轮未实现鼠标 orbit/缩放交互，也未把区域节点接入 Object/Spatial 编辑语义（ADR-0002/0003 范围）。
- 有 EWMH 窗口管理器时的 widget 降级路径、RandR 热插拔与多 DPI 仍沿用 Phase 1 的未验证项。
- 动画与文字为独立层次；未声称完整 3D 字体排版或空间组合引擎已完成。
