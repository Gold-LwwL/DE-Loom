# 12 --- Persistence and History

## 1. Git 管理的定义

适合放入 Git： - Loom 配置模板。 - 对象类型定义。 - 命令定义。 -
插件清单。 - 主题和布局模板。 - Recipe / Workflow 定义。 - 文档和 ADR。

Git 不应作为高频运行状态数据库。

## 2. SQLite 管理的运行状态

适合 SQLite： - 对象实例和关系索引。 - 任务状态。 - 事件和决策记录。 -
历史快照索引。 - 用户待答问题。 - 应用实例和插件实例。 -
调试会话和诊断结果。

任务迁移的 durable 检查点（`loom_task_checkpoints`）与带关联/因果标识的
事件字段（`observed_at_ms`、`correlation_id`、`causation_id`）也属于运行状态
持久化，需随 schema 迁移策略一起管理。

大文件留在文件系统，数据库只存引用、元数据和必要索引。

## 3. SQLite 约束

-   使用 WAL。
-   明确单写队列或 Single Writer 模型。
-   多读连接。
-   长事务不得阻塞 UI。
-   定义 schema version 和迁移策略。
-   使用事务保证状态迁移和事件记录一致。
-   正确处理 WAL 备份：使用 SQLite Online Backup API
    或协调备份，不能忽略 WAL 直接复制主数据库文件。

## 4. 事件与快照

事件用于解释状态如何变化；快照用于加速恢复和历史查询。事件需要版本化、去重和保留策略。高频资源监控数据优先使用内存环形缓冲、采样和聚合，避免每秒写入主对象表。

## 5. 数据恢复

启动时： 1. 检查数据库和 schema。 2. 恢复未完成事务。 3.
读取最近快照和事件游标。 4. 与真实进程、Worker、应用和资源状态对账。 5.
将无法确认的外部副作用标记为待恢复。 6. 再允许 Brain 恢复调度。

## 6. 备份与导出

备份和导出继续以 SQLite 数据库和事件日志为基础。

## 7. P9-P11 事件桥接

`EventStore` 在写入 SQLite 后把同一事件发布到 Runtime 的 `EventBus`：

```text
业务模块 -> EventStore -> SQLite
                    |
                    v
                 EventBus
                    |
                    v
              StateCollector
```

重要事件持久化，状态快照由 StateCollector 在内存中维护。桌面重启后
`restore_app_runs()` 从 `app.lifecycle` 事件恢复应用时间轴。

当前事件 payload 仍是文本键值格式，尚未升级为结构化 JSON/Protobuf。

提供一致性备份、恢复测试和可读导出。备份恢复必须经过实际演练，不能只验证备份文件存在。
