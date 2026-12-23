# 09 --- Task Engine and Production Scheduler

## 1. Task 是持久化对象

任务至少包含：
`task_id, identity, description, inputs, parameters, dependencies, priority, state, progress, execution, result, history, recovery_policy, created_at, updated_at`。

任务不是简单进程，也不能只存在于内存。

## 2. 状态机

建议状态：
`DRAFT -> VALIDATING -> READY -> APPROVED -> QUEUED -> RUNNING -> COMPLETED`

异常/中间状态：
`FAILED, PAUSED, BLOCKED, CANCELLED, NEEDS_USER_INPUT, RECOVERY_REQUIRED`。

每次状态迁移必须验证合法性并记录事件。状态机应支持版本演进。

## 3. Recipe / Workflow / Execution

-   Recipe：如何完成一类工作的可复用剧本。
-   Workflow：本次工作的依赖图和步骤结构。
-   Execution：一次真实运行实例。

执行绑定不可变的 Recipe/Workflow
版本。修改原定义不能改变正在运行的执行实例。

## 4. 验证与授权

支持 Dry-run、单元测试、集成测试和 Validate。需要授权的任务必须经过
APPROVED。AI 提议不能自动批准。

## 5. 外部副作用和恢复

Execution 记录： - 已完成步骤。 - 外部副作用。 - 幂等性。 - 检查点。 -
可安全重试步骤。 - 补偿动作。 - 不确定完成状态。

重启后不能盲目重跑删除、付款、配置写入、网络变更等操作。状态不确定时进入
`RECOVERY_REQUIRED` 并请求核对。

任务迁移会写入 durable 检查点（`loom_task_checkpoints`，`TaskCheckpoint`），
重启恢复时可据此核对与补全最近状态。

## 6. Production Scheduler

负责： - CPU Worker Pool。 - GPU Resource Manager。 - 显存预算。 -
内存、磁盘和 IO 限制。 - 依赖就绪判断。 - 优先级和公平性。 -
并发限制。 - 暂停、取消、恢复。 - 重试和退避。 - 资源监控。

目标是最大化有效吞吐并维持交互响应，不是追求所有资源始终 100% 使用。

## 7. Worker

Worker 执行具体任务。每个 Worker 应提供： - 能力声明。 -
输入/输出契约。 - 资源需求。 - 启动、状态、取消和超时接口。 -
日志和结果。 - 幂等性说明。 - 健康状态。

Worker 不能绕过权限系统执行未授权操作。

## 8. Brain 的边界

Brain 只创建任务提案，不直接执行。用户确认后任务才进入 Scheduler。

## 9. P10 WorkerRegistry

Scheduler 通过 `WorkerRegistry` 按 execution type 创建 Worker：

```text
object_lookup
application_action
command_execution
document_operation
```

注册信息包含名称、版本、描述和能力列表。重复注册返回失败，未注册类型
返回空 Worker，旧 `WorkerFactory` 仅作为兼容回退。

Worker 事件会进入 EventBus：

- `scheduler.worker.registered`
- `worker.started`
- `worker.completed`
- `worker.failed`

`StateCollector` 据此维护 Worker 的注册、运行、完成和失败状态。

Brain 决定任务目标和协调策略；Task Engine 管任务事实；Scheduler
管资源分配；Worker 做实际工作。四者职责不可混淆。
