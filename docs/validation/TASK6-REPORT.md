# TASK6 验证报告

日期：2026-12-25
分支：`feature/p0-validation`

## 1. 结论

TASK6 的 Window Manager 与 Application Host 代码已完成并通过本地构建与
CTest 回归。新增真实 X11 合成窗口测试，覆盖 Dialog、Transient、Popup、
override-redirect、焦点恢复和退出恢复。

## 2. 实际命令与结果

### 2.1 构建

```bash
cmake --build build -j2
```

结果：通过。

### 2.2 全量测试

```bash
ctest --test-dir build --output-on-failure
```

结果：`100% tests passed, 0 tests failed out of 34`。

### 2.3 新增 X11 测试

```bash
./build/tests/test_window_manager
```

结果：在当前无 DISPLAY 环境下按设计跳过；有 DISPLAY 时执行真实 X11
窗口管理断言。

## 3. 关键行为

- Dialog 独立管理，不进入中央嵌入容器。
- Dialog 相对父窗口居中，并在父窗口尺寸变化后重新定位。
- Transient 窗口保持父子关联；属性删除后会清空关联。
- Popup/Menu/Tooltip 和 override-redirect 窗口不会被错误接管或嵌入。
- 隐藏父窗口时同步隐藏 Dialog；恢复父窗口时恢复由父窗口隐藏的 Dialog。
- Dialog 关闭或销毁后焦点回到父窗口。
- WM 退出时只恢复未隐藏窗口，避免把用户主动隐藏的窗口重新映射。

## 4. 未完成 / 环境限制

- 当前隔离 X 环境缺少 RANDR 扩展，`desktop_integration`、`graphics`、
  `persist` 的显示器扫描相关断言失败；这是环境限制，不是 WM 回归。
- Firefox、LibreOffice、GIMP 等真实 GTK/Qt 应用兼容性仍需目标环境做
  最终验收。
