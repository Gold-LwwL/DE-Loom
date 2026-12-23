# P9 Runtime EventBus 实施结果

日期：2026-12-22

## 1. 实施前问题

- `StateCollector` 没有订阅 `SessionRuntime` 实际使用的 `EventBus`。
- `EventStore` 只写 SQLite，不向运行中的事件总线发布事件。
- Brain 无法读取应用、任务、Worker、对象和显示器的实时状态。
- Desktop 的焦点、布局、显示器和应用生命周期事件没有统一进入状态采集链路。

## 2. 实际修改

- `ApplicationRuntime` 成为唯一 `EventBus` 所有者，`SessionRuntime` 通过依赖注入把同一个总线交给 `EventStore` 和 `StateCollector`。
- `EventStore::set_event_bus()` 建立持久化到运行中事件总线的桥接。
- `StateCollector::subscribe()` 真实订阅总线，析构和 `unsubscribe()` 自动清理订阅。
- `StateCollector::Snapshot` 增加 Worker、对象索引和显示器状态。
- `Brain::state_snapshot()` 暴露实时状态查询。
- Desktop 增加 `desktop.started`、`desktop.ready`、`desktop.focus.changed`、`desktop.layout.changed`、`desktop.monitor.changed`、`desktop.shutdown` 事件。

## 3. 新增接口和类

- `EventStore::set_event_bus(EventBus*)`
- `StateCollector::Snapshot::workers`
- `StateCollector::Snapshot::objects`
- `StateCollector::Snapshot::object_index_state`
- `StateCollector::Snapshot::monitors`
- `Brain::state_snapshot()`

## 4. 依赖关系

```text
ApplicationRuntime
  -> EventBus
       -> EventStore
       -> StateCollector
            -> Brain
```

## 5. 已完成

- 统一 EventBus 所有权和生命周期。
- 应用、任务、调度器、对象、桌面事件进入同一采集链路。
- 状态快照包含采集时间、版本、应用、任务、Worker、对象和显示器状态。
- 订阅在模块销毁时自动取消。

## 6. 未完成

- 事件 payload 仍是文本键值格式，尚未升级为结构化 JSON/Protobuf。
- 高频状态事件尚未做聚合持久化。
- 对象实时同步仍依赖主动扫描，不是 inotify 增量事件。

## 7. 测试证据

- `test_p0_runtime`：EventBus 发布/订阅、StateCollector 真实事件、Worker/对象/显示器快照字段通过。
- `test_event_bus`、`test_event_store`、`test_session_runtime`：通过。
- `ctest --test-dir build --output-on-failure`：30/30 通过。

