# 13 --- Platform and Build

## 1. 第一阶段平台

-   Gentoo Linux。
-   Linux From Scratch。
-   X11。
-   NVIDIA 与 Intel 显卡驱动优先验证。
-   AMD 显卡作为兼容扩展目标。

未来预留 FreeBSD，不要求第一阶段实现。

## 2. 平台抽象

POSIX 能力优先。Linux 特有功能放在 Linux Backend： - procfs / sysfs。 -
Linux 设备信息。 - GPU 监控。 - Linux 专有进程和文件系统接口。

未来 FreeBSD Backend 可使用 sysctl、kvm
和对应图形驱动接口。上层领域模块不应直接读取 Linux 专有路径。

## 3. 启动

第一阶段支持 `startx`。不依赖 systemd，也不绑定某个 Display
Manager。Session Bootstrap 负责： - 环境与显示检测。 - X11 连接。 -
字体与输入法准备。 - 数据库初始化。 - 核心模块启动。 - 桌面启动。 -
退出与清理。

## 4. 构建

使用 CMake。建议目标： - `loom-platform` - `loom-graphics` -
`loom-x11` - `loom-interaction` - `loom-domain` - `loom-brain` -
`loom-task` - `loom-scheduler` - `loom-desktop` - `loom-session` -
`loom-tests`

具体拆分由 P0/P1 的依赖验证确定，不要为了目标数量过度拆库。

## 5. 依赖评估方向

候选库需验证 Gentoo/LFS 可用性、许可证、维护状态和版本： -
XCB/Xlib：X11。 - OpenGL/GLX/EGL：渲染。 -
Cairo/Pango/HarfBuzz/FreeType/Fontconfig：2D 和文字。 -
SQLite：持久化。 - ICU：Unicode 辅助能力（按需）。 -
Fcitx5：输入法集成。 - Clang tooling：C/C++ 结构解析（后期）。 -
Eigen/Boost.Math 等：数学服务（后期）。

不得仅因列在文档中就一次性引入所有依赖。
