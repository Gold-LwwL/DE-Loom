# 时间轴

底部时间轴显示主机当前运行状态、应用活动区间、任务区间、配置变更和事件。

## 时间布局

- 时间轴分为五份：左侧三份是过去，右侧两份是未来。
- 当前时间位于宽度 3/5 处，用一条主时间线标出。
- 有内容的区间显示具体时间；没有内容的刻度显示日期、星期或月份。
- 刻度会随缩放自动切换：长时间窗口显示月份，中等窗口显示日期，短时间窗口显示星期。

## 轨道

- 主轨道：主机运行状态和当前时间。
- 应用轨道：每个嵌入应用的活动区间。
- 任务轨道：任务排队、运行、完成或失败区间。
- 未来区间：已授权或准备中的任务以轮廓区间显示在未来区域。

## 命令

```text
timeline replay
timeline replay on
timeline replay off
timeline zoom in
timeline zoom out
timeline pan left
timeline pan right
timeline pan left 30
timeline select <activity_id>
```

- `replay`：开启或关闭时间轴回放。
- `zoom in` / `zoom out`：放大或缩小时间窗口。
- `pan left` / `pan right`：平移时间窗口，可带秒数。
- `select <activity_id>`：选中一个活动区间，时间轴 HUD 显示它的详细信息。

## 历史与对比

```text
history object <ID>
history task <ID>
compare object <ID>
compare task <ID>
```

`history` 查询对象或任务在事件存储中的历史；`compare` 把当前状态与最近历史事件对比。

## 刷新

- `F3` 切换回放。
- `F4` 刷新对象、任务与时间轴。
- 应用启动、关闭、任务状态变化和配置修改都会写入事件存储，并自动刷新时间轴。
