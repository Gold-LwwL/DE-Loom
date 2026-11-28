# P5 --- Temporal, Task and Scheduler

## 目标

实现持久化任务生命周期、资源调度和时间轴基础。

## 范围

-   Task 状态机。
-   Recipe / Workflow / Execution 分离。
-   依赖图和并行任务。
-   Worker 接口与最小 Worker Pool。
-   CPU 资源预算。
-   GPU Resource Manager 接口（初期可先报告能力，不做复杂调度）。
-   事件时间、计划时间、实际时间。
-   时间轴 Live/History 基础视图。
-   检查点和安全恢复。

## 验收

-   多任务并行运行。
-   任务状态跨重启持久化。
-   不确定外部副作用进入恢复确认状态。
-   Scheduler 不执行业务逻辑。
-   Brain 只通过 Task/Scheduler 接口协调。
