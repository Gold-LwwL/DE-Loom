# 桌面布局

桌面由五个区域组成，每个区域都是独立的 X11 子窗口，并带有自己的三维面板：

| 区域 | 名称 | 内容 |
| --- | --- | --- |
| 顶部 | header | 状态、时钟、当前命令提示 |
| 左侧 | navigation | 对象导航与选中项 |
| 中央 | central | 嵌入应用或命令/手册输出 |
| 右侧 | context | 选中对象的上下文与关联 |
| 底部 | timeline | 时间轴、事件与活动区间 |

## 调整区域尺寸

`layout` 直接设置区域尺寸（像素）：

```text
layout navigation 260
layout timeline 180
layout central 700
```

`board` 以当前尺寸为基准做相对调整，`0` 表示恢复默认：

```text
board[left] width -5[px]
board[right] width +10[px]
board[top] height 0
board[bottom] height -20[px]
board[center] width -40[px]
```

- 区域名：`left` / `right` / `top` / `bottom` / `center`，也接受 `navigation` / `context` / `header` / `timeline` / `central`。
- `width` 与 `height` 决定调整方向；`wight` / `hight` 是兼容别名。
- 值可以写成 `-5`、`+10` 或带 `[px]` 的 `-5[px]`。

## 中央区域

```text
central full
central half
```

- `central full`：嵌入应用占满中央区域。
- `central half`：嵌入应用保留边距，中央区域留出一半空间。

## 停靠位置

```text
dock left
dock center
dock right
```

把嵌入应用停靠到左侧导航区、中央区或右侧上下文区。

## 字体与颜色

```text
font 16
color bg #101418
color grid #2a3540
color node #4a9eff
color warn #ffcc33
color alert #ff4455
color reset
```

- `font` 接受 8 到 40 的字号，同时作为中央 HUD 的参考字号。
- `color` 的角色为 `bg`、`grid`、`node`、`warn`、`alert`；`color reset` 恢复主题默认。
