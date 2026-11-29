# P3 Interaction and Brain Report

Date: 2026-11-29
Phase: P3-INTERACTION-AND-BRAIN
Branch: feature/p0-validation

## 交付内容

- 统一 Operation 引擎（docs/06）：Operation 结构（operation_id/type/targets/params/
  origin/context_id/requested_by/permission_scope/idempotency_key）、OperationResult、
  按类型注册处理器、幂等与权限校验、事件发射；不执行任何 shell 命令。
- 命令解析器：`<verb> <object> [...] [to <value>]`、引号与转义、`attr[ext]`
  属性语法（如 `archive[7z]`），生成统一 Operation。
- 上下文快捷键：context profile + 冲突检测（conflicts），resolve 为 Shortcut 源操作。
- Fcitx5 集成层：检测 fcitx5、准备 XMODIFIERS/GTK_IM_MODULE/QT_IM_MODULE 环境、
  桌面启动日志记录输入法状态。
- Brain（docs/03 第一版 + docs/14 边界）：StateCollector、DecisionEngine（规则优先：
  已知业务命令带目标 -> 提案任务；不明命令 -> 持久化用户问题；可转模型咨询）、
  Task 提案（Draft，仅提案不执行）、持久化用户问题、Patrol 定时巡检（过期问题、
  超时任务），重启从持久化恢复（recover）。
- Model Gateway：libcurl HTTP 接口（POST /api/generate），默认关闭；建议性输出，
  不自动授权；模型不可用时系统继续运行。
- Task 状态机（docs/09）：合法迁移校验、历史记录（SQLite）。

## 验证结果（P3 验收）

| 验收项 | 结果 |
|--------|------|
| 命令、快捷键和图形操作可调用同一 Operation | PASS — 命令解析生成 Operation；快捷键 resolve 为 Shortcut 操作；图形 Mouse origin 操作走同一引擎（test_interaction） |
| Brain 接收请求、创建任务提案、跟踪状态 | PASS — CLI request 产出 task（draft）；status/patrol 跟踪 |
| 不确定问题咨询本地模型 | 接口预留且可用（disabled 时优雅跳过）；本环境沙箱阻断本机 TCP，成功路径待配置后补测 |
| 无法确定时向用户创建问题 | PASS — 未知命令创建持久化 pending 问题 |
| 用户答复后流程继续 | PASS — answer 后按答复文本创建新任务提案 |
| Brain 不直接执行具体业务命令 | PASS — 引擎仅接受提案/问题，无 shell 执行路径 |
| Brain 重启后恢复待处理事项 | PASS — recover 从 SQLite 读取任务/问题并报告 |

ctest 6/6 passed（event_bus、event_store、desktop、graphics、task_state_machine、
interaction）。原始日志：docs/validation/logs/p3-interaction-brain.log

## 已知限制（如实记录）

- 模型成功响应路径：本沙箱环境阻断本机 TCP 回环连接（与 P0 观察一致），仅验证了
  "模型不可用时系统继续运行"降级路径；成功响应需用户配置本地模型（HTTP 接口已就绪）。
- Fcitx5 候选窗自动触发验证仍受限于无真实合成输入（XTest 仅提供 fake 事件），
  已在 P0.6 记录；本阶段实现环境准备与焦点绑定，候选窗集成实测留待有真实输入的环境。
- 图形交互（鼠标/拖放转 Operation）的完整 UI 接线在后续交互层阶段补齐，引擎层已支持
  Mouse/DragDrop origin。
