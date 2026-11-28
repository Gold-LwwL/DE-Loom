# P0 Technical Validation Report

Date: 2026-11-28
Phase: P0-TECHNICAL-VALIDATION
Branch: feature/p0-validation

## 1. 环境检查结论

目标 Gentoo（2.18，Linux 7.0.12-gentoo-r1），用户 zk（uid 1000，wheel/video/input）。

| 检查项 | 结果 |
|--------|------|
| 编译器 | g++/gcc 16.2.1（C++20 编译通过），clang++ 23.1.6 |
| 构建 | CMake 4.3.6 + Ninja 1.13.2 |
| X11 | Xorg 1.21.1.26、Xlib 1.8.14、XCB 1.17.0（含 composite/damage/dri3/glx/present/ewmh/cursor 扩展） |
| X11 扩展头 | XInput2、XKB、XTest、XRes、XFixes、XShm、xf86vm 均存在 |
| 图形 | Mesa（libGL/EGL/GLX、libdrm、libgbm、Intel modesetting DRI）；`xorg.conf.bak` 含 glx/modesetting 配置 |
| GPU | Intel Alder Lake-S GT1 [UHD Graphics 730]；本机无 NVIDIA 硬件（历史 Xorg 配置含 nvidia_drv，实际硬件为 Intel） |
| 测试 X | :0 可达（DISPLAY=:0），无窗口管理器，顶层客户端为 root 直接子窗口 |
| 应用 | xterm 411、Emacs 31.1、mpv、ffmpeg、xclock、xeyes、fcitx5（二进制在，无开发包）；无 GIMP/LibreOffice/Firefox/Chromium |
| 工具 | xwininfo、xprop、xlsclients 存在；strace 存在；gdb 缺失；valgrind 缺失 |

关键环境事实（写入 P1 前需确认）：
- 本机只有 Intel GPU 与 modesetting 驱动；NVIDIA 驱动模块存在但无 NVIDIA 硬件，P0.4 的 NVIDIA 部分无法在本机实测，只能记录 Intel 路径。
- 无 Xvfb/Xephyr，X 测试只能在真实 X server :0 上运行。
- 无 sudo；包安装不可行，缺失依赖（xcb-util 部分模块、GL/EGL/GLX pkg-config 等）无法通过安装补齐，只能以现有头文件+运行时库直接编译链接。
- fcitx5 二进制存在但无开发包，输入法集成验证推迟到 P1。

## 2. 技术决策记录

### 2.1 Xlib vs XCB
采用 **Xlib 作为 P0 主接口**（见 P0.1 验收要求需记录理由）。理由：
- 本环境 Xlib 1.8.14 完整可用，XInput2/XKB/XTest 等扩展头全部存在；XCB 的 xcb-util 部分模块（wm/keysyms/image/render-util/cursor）缺开发胶水，调试成本更高。
- 重父化、焦点、窗口树诊断等 P0 核心需求 Xlib 完全覆盖；未来需要 XCB 特有能力（Present/DRI3 交换链探测）时，可用 Xlib-XCB interop 平滑迁移，不改变 P0 已验证链路。

### 2.2 重父化设计（P0.2）
- `WindowDiscoverer`：枚举 root 直接子窗口，逐窗口查询真实 parent（每个子窗口单独 XQueryTree）、读取 `_NET_WM_NAME`→`WM_NAME` 回退、`_NET_WM_CLASS`→`WM_CLASS` 回退、`_NET_WM_PID`。
- `ReparentEngine::attach`：先 unmap 目标窗口 → `XReparentWindow` 到 host → `XMapWindow` → `XConfigureWindow`（CWWidth|CWHeight）按 host 尺寸缩放 → `XSync`。
- `ReparentEngine::detach`：先 `XConfigureWindow` 恢复尺寸 → 移回 root（temporary parent）→ 映射。
- 所有 X11 资源 RAII 管理；X 错误通过 `DisplayConnection` 安装的 Xerror handler 打印（serial/code/request/resource），失败不再静默返回。
- Xlib Status 语义注意：非零=成功、零=失败；`XQueryTree` 返回非零=成功。

## 3. P0.1 结果：X11 基础窗口（PASS）

- CMake 最小工程 + `loom-x11` 库（DisplayConnection / BasicWindow RAII）+ `x11-basic-window` 可执行。
- 验证：在 :0 创建 800×600 窗口；事件泵处理 Expose；RAII 析构销毁窗口；退出码 0，退出后无残留客户端窗口。
- 日志：`docs/validation/logs/p0.1-basic-window.log`

## 4. P0.2 结果：真正重父化嵌入（PASS）

- 用 `reparent-test` 启动 xterm，按 `_NET_WM_PID` 精确匹配新窗口；重父化到 Loom host 容器；验证窗口树变化；resize、detach 回 root；清理启动的进程。
- 关键证据（窗口树诊断）：
  - 重父化前：xterm `0x1c0000c` parent = `0x3d1`（root）
  - 重父化后：xterm `0x1c0000c` parent = `0x1600001`（loom host container）
- PASS 断言：`target is child of host`；attach=OK；detached；exit=0。
- 日志：`docs/validation/logs/p0.2-reparent-xterm.log`

## 5. P0 子任务状态总览

| 任务 | 状态 | 证据 |
|------|------|------|
| P0.1 X11 基础窗口 | PASS | docs/validation/logs/p0.1-basic-window.log |
| P0.2 真正重父化嵌入 | PASS（窗口树证据 + 焦点 PASS） | docs/validation/logs/p0.2-reparent-xterm.log |
| P0.3 复杂应用兼容 | 部分 PASS（xterm/Emacs/mpv；GIMP/LibreOffice/Firefox 未安装） | docs/validation/logs/p0.3-compat-matrix.log |
| P0.4 合成与帧同步 | 部分 PASS（扩展清单/滚动/视频；VSync 未做绝对断言） | docs/validation/logs/p0.4-composite-frame-sync.log |
| P0.5 多屏 | 受限（单屏 HDMI-1 1920x1080@60；热插拔无法测） | docs/validation/logs/p0.5-multiscreen.log |
| P0.6 字体与输入法 | 字体 PASS；输入法候选窗未验证（P1 补） | docs/validation/logs/p0.6-fonts-input.log |
| P0.7 事件与 Brain 原型 | PASS（事件/问题持久化/重启恢复/降级；模型接口预留） | docs/validation/logs/p0.7-brain-prototype.log |

## 6. 已知限制（P0 内未完成）

1. **输入法候选窗（P0.6）**：fcitx5 在 :0 上已就绪（窗口树中可见 "Fcitx5 Input Window"
   override-redirect 窗口），嵌入客户端焦点 PASS；但本机 Xlib/XTest 客户端库只暴露
   `XTestFakeKeyEvent`，fake 事件绕过 X server 输入管线，XIM 客户端不消费，候选窗未出现。
   P1 必须以真实输入事件（XInput2 注入或物理输入）实现并实测候选窗集成，P0 不伪装成功。
2. **复杂应用兼容（P0.3）**：GIMP/LibreOffice/Firefox 未安装且本机无 sudo，矩阵中标记"未安装"，
   不得由 xterm/Emacs/mpv 的成功推断其兼容性。
3. **VSync/帧同步（P0.4）**：Composite/DAMAGE/Present/SYNC/GLX/DRI3 扩展均在，滚动与视频嵌入
   PASS；但未做"绝对无撕裂"断言（docs/04 要求），高刷新率/多刷新率场景无法在本单屏 60Hz 机器验证。
4. **多屏（P0.5）**：单输出环境，一主多从与热插拔留待硬件可用时补测。
5. **模型咨询（P0.7）**：HTTP 接口已实现且默认关闭；本沙箱环境阻断本机 TCP 回环，无法完成
   "成功响应"路径实测；已验证模型不可用时系统继续运行。用户后续配置本地模型后补测成功路径。
6. **遗留测试进程**：本次验证产生的测试 xterm/fcitx5 进程可能仍在 :0 上运行（`pgrep xterm`、
   `pgrep fcitx5`），请手动确认清理；不影响构建与验证结论。
7. **WindowDiscoverer 说明**：discover() 只枚举 root 直接子窗口（当前无 WM 的会话形态）；
   有 WM 时需改为 `_NET_CLIENT_LIST` 或 frame 解析，列入 P1。

## 7. 停止条件检查

- 重父化真正嵌入：已验证（窗口树证据，非截图）。
- 焦点：嵌入窗口 XSetInputFocus/XGetInputFocus PASS。
- 输入法/驱动同步：存在已知限制（见第 6 节），按文档要求先报告，不擅自把嵌入降级为截图式。

## 8. 下一步（P1 拆解建议）

1. 桌面主窗口与布局骨架（一主多从、中央容器）。
2. X11 嵌入层产品化：`_NET_CLIENT_LIST` 发现、WM frame 处理、焦点/键盘/鼠标转发、
   XIM/fcitx5 候选窗集成与实测。
3. 渲染路径选型落地（GLX/EGL + Composite/Present），帧同步监测。
4. 事件/Brain 产品化：事件持久化重放、Task 提案、模型网关成功路径。
5. 多屏与热插拔（硬件可用后）。
6. 依赖/许可证清单与构建文档整理。
