# TASK5 验证报告

日期：2026-12-23
分支：`feature/p0-validation`
基线提交：`5a7b858`

## 1. 结论

TASK5 的代码路径已在隔离 X 会话中完成构建和测试验证：

- Loom 能抢占 `SubstructureRedirectMask`，冲突时明确失败。
- `MapRequest` / `ConfigureRequest` 有最小处理路径。
- override-redirect 窗口不会被重父化。
- 窗口标题来自 `_NET_WM_NAME` / `WM_NAME`，不再被 `WM_CLASS` 替换。
- 重父化成功由 `XSync` 后的父窗口确认。
- 中央容器不再创建 GLX 子窗口，`LOOM_SPATIAL=0` 可正常启动并嵌入 xterm。
- 全量 `ctest` 33/33 通过。

真实 Xorg 会话、Emacs/mpv/GIMP/LibreOffice/Firefox、fcitx5 候选窗、多屏热插拔、剪贴板、拖放、崩溃自动拉起仍标记为 **NOT VERIFIED**。

## 2. 实际命令与结果

### 2.1 构建

```bash
cmake --build build -j2
```

结果：通过。

### 2.2 全量测试

```bash
DISPLAY=:99 ctest --test-dir build --output-on-failure --timeout 60
```

结果：`100% tests passed, 0 tests failed out of 33`。

### 2.3 新增 X11 测试

```bash
DISPLAY=:99 ./build/tests/test_wm_detector
DISPLAY=:99 ./build/tests/test_x11_embedding
DISPLAY=:99 ./build/tests/test_x11_wm
```

结果：

- `test_wm_detector: PASS`
- `test_x11_embedding: PASS`
- `test_x11_wm: PASS`

### 2.4 无 GLX 启动

```bash
DISPLAY=:99 LOOM_SPATIAL=0 LOOM_LOG_DIR=/tmp/loom-task5-run \
  ./build/tools/loom-desktop --close-after-ms 3000
```

结果：退出码 0，桌面正常启动和关闭。

```bash
DISPLAY=:99 LOOM_SPATIAL=0 ./build/tools/loom-desktop --dump-desktop
```

结果：退出码 0；输出 5 个布局容器，中央容器 `584x538`，无 GLX 子窗口。

### 2.5 无 GLX 嵌入 xterm

```bash
DISPLAY=:99 LOOM_SPATIAL=0 ./build/tests/test_desktop_e2e
```

结果：`desktop_e2e_test OK`。

### 2.6 禁用假原子名

```bash
rg -n "XCHI_BASE_REDIRECT|WM_ACTION|WM_EXIT|_NET_SUPPORTING_WM_CM" \
  src tests tools docs README.md
```

结果：仅 `tests/test_wm_detector.cc` 的禁用名单中出现；产品代码和文档正文无残留。

### 2.7 补丁检查

```bash
git diff --check
```

结果：通过。

## 3. 关键行为

- `WmDetector` 只认 `_NET_SUPPORTING_WM_CHECK` 和 `_NET_WM_CM_S<screen>`。
- Loom 启动时抢占 root 的 `SubstructureRedirectMask`；冲突时记录原因并退出。
- `MapRequest` 直接映射；`ConfigureRequest` 应用请求几何，避免自循环。
- override-redirect 窗口跳过重父化。
- `ReparentEngine::attach/detach` 以 `XSync` 后的 `XQueryTree` 父窗口作为成功依据。
- 中央容器只保留客户窗口和必要背景；左右/顶/底仍可走 Cairo。
- 嵌入等待期间会抽取 `MapRequest` / `ConfigureRequest`，避免 Loom 自己阻塞 xterm 映射。

## 4. 未验证项

以下项目在当前隔离 Xdummy 环境中没有真机证据：

- 真实 Xorg `:0` 会话下的窗口管理器行为。
- Emacs、mpv 重父化。
- GIMP、LibreOffice、Firefox 的对话框和 transient。
- fcitx5 候选窗。
- 多屏热插拔。
- 剪贴板。
- 拖放。
- 崩溃后自动拉起应用。

## 5. 备注

- 本报告对应改动随本次提交入库。
- `docs/adr/0009-loom-is-the-window-manager.md` 已新增并标记 Accepted。
- `docs/adr/0007-spatial-region-rendering.md` 已追加中央 GLX 暂停说明。
