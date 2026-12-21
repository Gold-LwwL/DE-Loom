# 命令接口

按 `F1` 进入命令模式。命令模式会接管键盘，中央区域显示输入行、补全候选和操作提示。

## 基本编辑

- `Tab`：补全当前命令、子命令或参数。
- 连续 `Tab`：在多个候选之间循环。
- `Up` / `Down`：浏览命令历史。
- `Enter`：执行当前命令。
- `Esc`：退出命令模式，键盘交还给中央应用。

## 帮助

- `help`：列出全部命令、用法和说明。
- `help app`：查看 `app` 命令的参数、子命令和示例。
- `help box`：查看启动盒的用法。
- `help timeline`：查看时间轴命令。
- 在命令模式中输入 `?`（行首或空格后）会直接打开对应主题的帮助。

## 输出与翻页

命令的详细输出显示在中央区域，不再压缩成一行。内容超过一屏时：

- `PageUp` / `PageDown` 翻页。
- 页脚显示当前页码和总页数。
- `status` 会显示当前 HUD 字号，方便对照阅读。

## 命令清单

| 命令 | 说明 |
| --- | --- |
| `help [命令]` | 命令面板 |
| `reload` | 重载对象、任务与时间轴 |
| `style dark\|neon\|paper` | 切换主题 |
| `speed off\|slow\|normal\|fast` | 调整三维动画速度 |
| `scan [路径]` | 重设工作区并重新扫描 |
| `status` | 显示主题、速度、扫描根和 HUD 字号 |
| `objects [关键字]` | 搜索并选中对象 |
| `select <编号\|next\|prev\|片段>` | 选择导航对象 |
| `tasks` | 任务统计 |
| `task <任务ID>` | 任务详情 |
| `request <文本>` | 提交任务请求，由 Brain 生成提案或问题 |
| `questions` | 查看待回答问题 |
| `answer <问题ID> <文本>` | 回答澄清问题 |
| `approve <任务ID>` | 授权任务进入可执行状态 |
| `run [timeout_ms]` | 后台调度已授权任务 |
| `cancel <任务ID>` | 取消任务 |
| `events [数量]` | 查看最近事件 |
| `history object\|task <ID>` | 查询时间轴历史 |
| `compare object\|task <ID>` | 对比当前状态与最近历史 |
| `timeline replay\|zoom\|pan\|select` | 时间轴回放、缩放、平移、选择 |
| `move <对象ID> <x> <y> <z>` | 移动对象空间位置 |
| `link <对象ID> <对象ID> [关系]` | 建立对象空间关系 |
| `app[<名称>] ...` | 嵌入应用、设置参数与环境变量 |
| `close` | 关闭当前嵌入应用（等价 `app close`，快捷键 `F8`） |
| `apps` | 列出内置应用 |
| `boxes` | 列出启动盒 |
| `box <名称> ...` | 创建和运行启动盒 |
| `layout <区域> <像素>` | 设置区域尺寸 |
| `board[<区域>] width <0\|±像素[px]>` | 相对调整区域尺寸 |
| `central full\|half` | 中央区域占满或留半 |
| `dock left\|center\|right` | 嵌入窗口停靠位置 |
| `font <8-40>` | 设置界面字号 |
| `color <角色> <#rrggbb>` | 设置颜色，`color reset` 恢复 |
| `manual [章节\|build\|close]` | 打开或生成手册 |
