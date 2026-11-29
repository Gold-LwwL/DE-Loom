# P5 Temporal, Task and Scheduler Report

Date: 2026-11-30
Phase: P5-TEMPORAL-TASK-SCHEDULER

## 交付内容

- Worker 接口（`loom::schedule::Worker`）与最小 Worker Pool（有界并发线程池）。
- Recipe / Workflow / Execution 分离：可复用定义与运行实例绑定。
- Scheduler：依赖图解析、并行调度（CPU budget）、状态机推进、恢复协调（恢复确认）。
- GPU Resource Manager：能力探测（i915 等内核驱动接口）。
- Timeline：Live/History 事件视图（occurred_at_ms 时间窗口）。
- 状态持久化与恢复：持久化 RUNNING/QUEUED 任务重启后进入 RecoveryRequired，需用户确认。

## 验收证据

- ctest 8/8 passed（含 scheduler 测试：workflow 验证、并行+依赖、状态持久化、恢复确认、timeline、GPU 探测）。
- 任务状态跨重启持久化：TaskStore 重建后状态不变。
- 不确定外部副作用进入 RecoveryRequired，不盲目重试。
- Scheduler 不执行业务逻辑；Worker 负责具体任务。

## 日志

原始日志：docs/validation/logs/p5-scheduler.log
