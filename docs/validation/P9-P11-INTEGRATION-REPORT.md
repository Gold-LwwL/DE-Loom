# P9-P11 集成验收报告

日期：2026-12-22
分支：`feature/p0-validation`
基线：`29ad632`

## 1. 集成链路

```text
Desktop Command
  -> Brain
  -> StateCollector Snapshot
  -> Task
  -> User Approval
  -> Scheduler
  -> WorkerRegistry
  -> ApplicationRegistry
  -> ApplicationAdapter
  -> X11 Embedding
  -> EventBus
  -> EventStore / StateCollector / Timeline
```

## 2. 功能状态

| 模块 | 状态 | 说明 |
|---|---|---|
| Runtime EventBus | 完成 | Runtime 统一持有，EventStore/StateCollector 真实接入 |
| StateCollector | 完成 | 应用、任务、Worker、对象、显示器、桌面状态可查询 |
| Brain 实时状态 | 完成 | `state_snapshot()` 暴露实时快照 |
| WorkerRegistry | 完成 | 四种 execution type 注册和分发 |
| CommandWorker | 完成 | 白名单、参数校验、超时、取消、输出收集 |
| DocumentWorker | 部分完成 | 读取完成，保存/编辑未实现 |
| ApplicationRegistry | 完成 | 应用身份、能力、状态、PID、窗口 ID |
| ApplicationAdapter | 完成 | Callback/X11/Process 三种适配器 |
| X11 嵌入 | 完成 | xterm 真实启动并嵌入中央区域 |
| 精确关闭 | 完成 | 按 application_id 关闭 |
| 应用恢复 | 未完成 | 只记录 Crashed，不自动重启 |
| 输入法/剪贴板/拖放 | 未完成 | 未纳入本阶段验证 |
| 对象实时同步 | 未完成 | 仍为主动扫描 |

## 3. 测试结果

```text
CMake Build: PASS
CTest: PASS 30/30
X11 E2E: PASS
Application Lifecycle: PASS
Brain E2E: PASS
Worker Dispatch: PASS
Event Persistence: PASS
```

## 4. 已知问题

- X11 E2E 关闭 xterm 时出现一次非致命 `BadWindow` 警告，测试仍通过。
- 事件 payload 仍为文本键值格式。
- Worker 超时后线程回收策略不完整。
- 应用崩溃自动恢复未实现。

## 5. 下一阶段

1. 实现应用崩溃检测和自动恢复策略。
2. 将事件 payload 升级为结构化格式。
3. 实现 DocumentWorker 保存、编辑和冲突检查。
4. 实现对象 inotify 增量同步。
5. 接入输入法、剪贴板和拖放真实验证。

