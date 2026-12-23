# P10 Worker Registry 实施结果

日期：2026-12-22

## 1. 实施前问题

- Scheduler 默认回退到 `ObjectLookupWorker`，无法按任务类型分发。
- Brain 创建的任务没有稳定 execution type。
- 应用、命令、文档任务没有独立 Worker 实现。
- Worker 能力无法被 Brain 和 Scheduler 查询。

## 2. 实际修改

- 新增 `WorkerRegistry`，按 execution type 注册、查询、创建和注销 Worker。
- Scheduler 优先从 Registry 创建 Worker，保留旧 WorkerFactory 作为兼容回退。
- Brain 规则引擎识别应用启动/关闭、命令检查、文档读取和对象查找，并设置对应 execution type。
- 新增内置 Worker：`object_lookup`、`application_action`、`command_execution`、`document_operation`。
- `CommandWorker` 实现白名单、参数校验、超时、取消、退出码和 stdout/stderr 收集。
- `DocumentWorker` 支持读取；未实现操作明确返回 unsupported。

## 3. 新增接口和类

- `WorkerRegistry`
- `RegisteredWorkerCapability`
- `make_command_worker`
- `make_document_worker`
- `make_application_worker`
- `ApplicationActionCallback`

## 4. 任务分发

```text
Task.execution
  -> ExecutionRequest.execution_type
       -> WorkerRegistry::create()
            -> ObjectLookupWorker
            -> ApplicationActionWorker
            -> CommandWorker
            -> DocumentWorker
```

## 5. 已完成

- 四种 execution type 可实际进入不同 Worker。
- Worker 注册、重复注册、未注册类型和注销均有测试。
- 命令执行不会把模型字符串直接交给 shell。
- 应用操作通过 `ApplicationRegistry::perform()` 进入应用管理体系。

## 6. 未完成

- DocumentWorker 尚未实现保存、编辑和冲突检查。
- Worker 超时后线程仍可能短暂运行，尚未实现强制线程回收。
- Worker 能力描述尚未被 Brain 用于自动规划，当前仍由规则引擎分类。

## 7. 测试证据

- `test_p0_runtime`：Registry 注册/查询/重复注册/注销、四种任务分发通过。
- `test_scheduler`：原有调度测试通过。
- `test_desktop_e2e`：Brain -> Task -> Scheduler -> ApplicationWorker -> xterm 嵌入通过。

