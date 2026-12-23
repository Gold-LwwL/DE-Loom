# 03 --- Loom Brain: Global Supervisor

## 1. 定义

Loom Brain
是系统级监督与协调核心。它管理用户交互、全局状态收集、流程协调、任务发布、异常升级和持续巡检。

Brain 不执行具体业务任务，不取代 Worker，不取代 Production
Scheduler，也不是一个仅提供聊天窗口的机器人。

## 2. 职责

1.  收集各模块、应用、任务和资源状态。
2.  接收用户请求并解析意图、上下文和约束。
3.  将目标转成 Task/Workflow 提案。
4.  检查依赖、权限、风险和资源前置条件。
5.  发布或更新任务。
6.  订阅执行事件并持续追踪。
7.  遇到不确定问题时请求本地模型分析。
8.  对模型建议执行规则检查和必要验证。
9.  无法可靠判断或需要授权时向用户提问。
10. 记录决策理由、证据、用户答复和后续动作。
11. 通过事件驱动和周期巡检保持全局状态一致。

## 3. 明确不负责的事情

-   不亲自编译代码、生成视频、修改网络配置或批量处理文件。
-   不绕过 Task Engine 创建不可追踪的任务。
-   不绕过 Scheduler 抢占资源。
-   不把模型回答视为事实或授权。
-   不直接执行模型生成的任意 shell 命令。
-   不把临时对话上下文当作持久化系统状态。

## 4. 内部组件

### State Collector

订阅各模块事件，按需查询当前状态。维护状态快照和数据新鲜度。每个状态必须标注来源、采集时间和可信等级。

### Event Manager

接收、校验、去重、持久化和分发事件。支持关联 ID、因果
ID、重试和死信记录。

### Decision Engine

结合策略、任务状态、权限、资源、历史决策和模型建议产生决策提案。决策应包含理由和证据引用。

### Task Dispatcher

通过 Task Engine 创建、修改、取消或发布任务；提交 Scheduler
的请求必须包含优先级、资源需求、依赖和批准状态。

### AI Consultation / Model Gateway

统一访问本地模型服务。模型提供分析、分类、解释、候选方案和风险提示。模型调用必须有超时、上下文预算、模型标识、请求记录和失败降级。

### User Interaction

统一管理通知、问题、确认、拒绝、延后和用户答复。用户问题必须持久化并能在桌面、命令入口等多个界面呈现。

### Patrol Engine

定时检查长期运行任务、无事件任务、等待依赖、资源异常、未回答问题和不一致状态。巡检频率可配置，采用退避，避免无效轮询。

## 5. 典型监督循环

``` text
Collect events
  -> update durable state
  -> classify urgency and scope
  -> inspect relevant task/workflow
  -> determine whether deterministic rules suffice
  -> if uncertain, consult local model
  -> validate recommendation and permissions
  -> if user input required, create durable question
  -> otherwise create/update task proposal
  -> dispatch through Task Engine
  -> observe execution events
  -> patrol until terminal or waiting state
```

监督循环必须有预算和停止条件，不能无限递归咨询模型或无限重试。

## 6. 不确定性与升级策略

优先顺序： 1. 已验证的确定性规则。 2. 已知模块状态和可查询证据。 3.
本地模型分析。 4. 受控的诊断任务。 5. 向用户询问。

以下情况应升级给用户： - 权限不足或需要授权。 -
操作不可逆或具有重大外部副作用。 - 证据冲突且无法消解。 -
模型置信度不足或模型不可用且规则无法判断。 - 需求本身存在歧义。 -
可能造成数据丢失、网络中断或服务停机。

用户问题字段建议：
`question_id, context_id, task_id, question, options, default_policy, risk, created_at, deadline, status, answer, answered_at`。

不得通过默认选项把高风险操作自动批准。

## 7. 决策记录

每次决策至少记录： - 决策 ID、时间、触发事件。 -
输入状态快照/证据引用。 - 使用的策略版本。 -
是否咨询模型、模型和版本。 - 候选方案与选择理由。 -
风险级别和授权依据。 - 是否询问用户及其答复。 - 产生的任务或操作 ID。 -
最终结果和后续评估。

## 8. Brain 状态持久化

至少保存： - 当前工作上下文。 - 活跃任务索引。 - 待处理事件游标。 -
待决策事项。 - 待用户回答问题。 - 最近状态快照。 - 决策历史。 -
巡检游标和下次巡检时间。 - 模型咨询记录（必要时做敏感信息脱敏）。

Brain 重启后先恢复状态、核对正在运行的任务和
Worker，再继续发布新任务。不能盲目重放有副作用的动作。

## 9. 与模型的接口

建议请求结构： - `consultation_id` - `purpose` - `question` -
`context_refs` - `evidence` - `constraints` - `risk_level` -
`response_schema` - `deadline`

建议响应结构： - `summary` - `hypotheses` - `recommended_actions` -
`required_evidence` - `risks` - `uncertainties` - `confidence` -
`needs_user_input`

模型响应只作为建议。若要转成任务，Brain
必须重新检查参数、权限、依赖和副作用。

## 10. 故障隔离

Brain 退出时： - 已运行 Worker 默认继续运行。 - Task Engine
保留任务状态。 - Scheduler 保留或安全释放资源租约。 -
外部应用继续运行。 - 事件先写入持久化队列或可恢复日志。 Brain 恢复后执行
reconciliation：比对任务、进程、应用、资源和事件状态。

## 11. 第一版范围

Brain 第一版只负责理解、观察、提案和协调，不直接执行应用、命令或文档操作。
模型输出只作为建议，必须经过结构验证、权限检查和用户确认。

## 12. P9-P11 实时状态接入

`StateCollector` 已真实订阅 Runtime 的 `EventBus`，Brain 通过
`state_snapshot()` 查询当前状态：

- 应用：已注册、运行中、焦点、异常退出。
- 任务：活动、等待、失败、完成。
- Worker：注册、运行、完成、失败。
- 对象：对象索引状态和对象数量。
- 显示器：名称、分辨率、主显示器和连接状态。
- 桌面：启动、就绪、布局、焦点、显示器和关闭状态。

Brain 规则引擎当前可识别：

- 应用启动/关闭 -> `application_action`
- 系统检查 -> `command_execution`
- 文档读取 -> `document_operation`
- 对象查找 -> `object_lookup`

模型不可用时回退到规则引擎；模型可用时只产生建议，不绕过用户确认。

第一版 Brain 只需： - 接收一个用户请求。 - 创建一个简单任务。 -
订阅任务状态。 - 周期巡检超时。 - 遇到不确定情况调用一个本地模型 HTTP
API。 - 无法确定时生成持久化用户问题。 - 用户回答后继续任务。 -
完整记录事件和决策。

不要在第一版实现自主规划所有系统工作。
