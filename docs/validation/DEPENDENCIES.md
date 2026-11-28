# P0 依赖与许可证清单

Date: 2026-11-28
Scope: 仅列出 P0 原型实际使用/验证的依赖，不预先引入 P1 依赖。

| 依赖 | 版本（本机） | 用途 | 许可证 | 维护状态 | 备注/替代 |
|------|-------------|------|--------|----------|-----------|
| libX11 (Xlib) | 1.8.14 | X11 窗口、重父化、事件 | MIT/X11 | 活跃 | 备选 XCB（1.17.0，已安装） |
| libXtst | 1.2.6 | XTest 按键注入（P0.6 工具） | MIT/X11 | 活跃 | — |
| X.Org X Server | 1.21.1.26 | 目标 X11 平台 | MIT/X11 等 | 活跃（发行版维护） | Wayland 非 P0 目标 |
| Mesa (libGL/EGL/GLX) | 本机构建 | GLX/EGL 运行时、Intel 驱动 | MIT | 活跃 | 专有 NVIDIA 不可用于本机验证 |
| SQLite | 3.54.1 | 事件/问题持久化 | Public Domain | 活跃 | — |
| libcurl | 8.23.0 | Model Gateway HTTP | curl (MIT-like) | 活跃 | 可替换为自研 HTTP（不推荐） |
| CMake | 4.3.6 | 构建 | BSD-3-Clause | 活跃 | — |
| Ninja | 1.13.2 | 构建后端 | Apache-2.0 | 活跃 | — |
| GCC / libstdc++ | 16.2.1 | C++20 编译 | GPLv3 + Runtime Exception | 活跃 | Clang 23.1.6 可替代 |
| Fontconfig | 2.18.4 | 字体匹配 | MIT-like | 活跃 | — |
| FreeType | 26.7.20 | 字形栅格化 | FTL / GPLv2 | 活跃 | — |
| HarfBuzz | 12.3.2 | 文本 shaping | MIT | 活跃 | — |
| Pango | 1.58.2 | 文本排版（验证） | LGPL-2.1+ | 活跃 | — |
| Cairo | 1.18.6 | 2D 绘制（验证） | LGPL-2.1 / MPL-1.1 | 活跃 | — |
| Noto CJK / Microsoft YaHei | 系统安装 | 中文渲染验证 | OFL / 专有（本机既有） | 字体 | 图标优先 SVG，符号按字符处理 |
| fcitx5（运行时） | 本机 | 输入法集成验证 | LGPL-2.1+ | 活跃 | 无开发包，候选窗集成留 P1 |
| xterm | 411 | 嵌入验证 | MIT/X11 | 活跃 | — |
| GNU Emacs | 31.1 | 复杂应用兼容验证 | GPLv3 | 活跃 | — |
| mpv | 0.42.0 | OpenGL 视频应用验证 | GPLv2+/LGPL | 活跃 | — |

## 未安装/未验证（本机限制）
- GIMP、LibreOffice、Firefox/Chromium：未安装，兼容性矩阵标记为未测。
- 专有 NVIDIA 驱动：本机无 NVIDIA 硬件，P0.4 仅记录 Intel/Mesa 路径。

## 说明
- 新依赖引入前需在 P1 重新评估用途、许可证、维护状态与替代方案（CLAUDE.md 第 7 节）。
- 本清单不构成对未安装软件兼容性的推断。
