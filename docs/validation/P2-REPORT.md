# P2 Graphics and Layout Report

Date: 2026-11-28
Phase: P2-GRAPHICS-LAYOUT
Branch: feature/p0-validation

## 交付内容

- 布局引擎 `layout`（docs/04 区域结构）：top/left/center/right/bottom 区域规格；
  `resize` 按窗口尺寸计算矩形、`adjust_region` 调整、`collapse_region`/`restore_region`
  折叠/恢复、`save_profile`/`load_profile` profile 保存/加载。
- 渲染层 `renderer`（Cairo-Xlib + Pango）：在区域容器窗口上绘制背景、边框、
  Unicode 中文标题、中央区域 SVG 图标；渲染驱动事件循环空闲路径，后台监控不阻塞 UI。
- `svg_icon`：librsvg 将 SVG 字节渲染为 Cairo 图像（缓存、容量与释放）。
- `frame_stats`：帧时间/平均 FPS/掉帧统计（目标 60Hz 基准），供诊断输出。
- `roles` / `monitors`：主从显示角色模型（LOOM_ROLE=master|slave）；
  RandR 输出枚举，检测 added/removed 输出（热插拔基础处理）。
- 集成：`LoomDesktop::init_graphics()` 绑定布局/渲染/帧统计/角色/监控扫描线程；
  桌面 `loom-desktop` 可启动、可退出。

## 验证结果（P2 验收）

| 验收项 | 结果 |
|--------|------|
| UI 不被后台任务阻塞 | PASS — 渲染在事件循环空闲路径执行；监控扫描运行后台线程（实测 3s 间隔无阻塞退出） |
| 区域可调整、折叠和恢复 | PASS — layout 单元测试（adjust/collapse/restore + profile round-trip） |
| 文字和 Unicode 显示正确 | PASS — Pango 中文标题在 5 个区域均渲染（渲染证据见下） |
| 主从显示角色明确 | PASS — LOOM_ROLE=master/slave 环境变量生效并记录日志 |
| 可复现的渲染测试记录 | PASS — `loom-render` 生成 5 个区域 PPM + frame-stats.txt |

单元测试 ctest 4/4 通过（event_bus、event_store、desktop、graphics）。

渲染证据（docs/validation/logs/p2-render/）：
- header.ppm 800x30, navigation.ppm 160x370, central.ppm 360x370,
  context.ppm 280x370, timeline.ppm 800x200（全部含中文标题像素与边框）
- frame-stats.txt: frames=147 avg_frame=186us fps~=89.60 dropped~=0
- desktop-slave-run.log: 主窗口+容器创建、display role=slave、HDMI-1 1920x1080 hz=60 primary=1、
  xterm 嵌入 central、干净退出、frame stats 落日志。

## 关键修复（本阶段）

- 容器窗口创建后 XMapWindow（未映射窗口取图/绘制 BadMatch）。
- 区域绘制使用容器窗口局部坐标（原用主窗口绝对坐标导致 context/timeline 文字画到窗口外）。
- XImage PPM 编码支持 24/32bpp 逐通道位移（原越界读取）。
- Monitor 析构：停止标志 + join，避免后台线程死等析构。
- FrameStats::summary 不重复加锁（std::mutex 不可重入死锁）。

## 已知限制

- 布局算法细节（折叠/缩放交互、布局 profile 保存恢复的交互界面）留 P3/P6 完善；
  P2 提供结构容器 + 计算引擎 + profile 文件读写。
- 渲染为 2D X11 路径（Cairo-Xlib），GLX/EGL 渲染路径与 VSync/Present 组合留 P3/P4。
- 多屏热插拔仅实现 RandR 枚举检测，无多屏角色切换交互（单屏环境验证）。
