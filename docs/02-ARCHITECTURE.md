# 02 --- Loom System Architecture

## 1. 架构分层

``` text
Presentation
  Desktop Shell / Panels / Timeline / Embedded Application Host
Interaction
  Input Routing / Operation Engine / Command Parser / Focus Context
Coordination
  Loom Brain / Event Bus / Model Gateway / User Interaction
Domain
  Object Engine / Temporal Engine / Task Engine / Editor / Composition
Execution
  Production Scheduler / Worker Runtime / Application Adapters
Infrastructure
  Persistence / Logging / Configuration / Platform / Graphics / X11
```

## 2. 一级模块

### Desktop Core

主窗口、会话生命周期、布局、焦点、显示器角色、桌面状态。

### Graphics and Scene

渲染、场景节点、裁剪、纹理、字体、帧同步、显示器输出。

### Interaction

键盘、鼠标、触摸板、快捷键 profile、命令输入、选择器、拖放、剪贴板。

### Brain

全局状态观察、决策协调、任务发布、模型咨询、用户交互和巡检。详见
`03-BRAIN.md`。

### Object Engine

发现文件、目录、应用、设备和其他资源；提供统一对象身份、标签、Box
和关系。

### Temporal Engine

事件时间、计划时间、实际时间、历史快照、回放和比较。

### Task Engine

持久化任务、依赖、状态机、取消、暂停、恢复、结果和执行记录。

### Production Scheduler

Worker Pool、CPU/GPU/内存/IO 资源预算、并发限制、优先级和重试策略。

### Editor Engine

原生格式解析器、Text/Structured/Spatial 多视图、源映射和安全写回。

### Composition Engine

节点、端口、连接、模块、工作流图、分支、合并和复用。

### Application Integration

X11 应用嵌入、应用能力发现、CLI/API/IPC/插件适配器。

### Persistence

SQLite、Git 管理的定义文件、事件日志、快照、备份和恢复。

### Platform Layer

Linux 后端与未来 FreeBSD 后端隔离；X11、文件系统、进程、设备、GPU
能力抽象。

## 3. 依赖方向

-   Presentation 依赖公开接口，不直接访问数据库表。
-   Brain 通过 Domain API 和 Event Bus
    协调，不直接操作模块内部数据结构。
-   Task Engine 不负责 CPU/GPU 资源分配。
-   Scheduler 不决定业务含义，只执行已批准的调度策略。
-   Worker 不直接修改 Brain 状态；通过结果和事件返回。
-   Editor 解析器不拥有文件格式的私有替代版本；原生文件是权威来源。
-   Platform Layer 不依赖上层业务模块。

禁止循环依赖。跨模块通信优先使用接口、消息和稳定
ID，不共享可变内部对象。

## 4. 进程模型建议

初期采用模块化单体，避免过早拆成大量服务： -
`loom-session`：启动和生命周期协调。 - `loom-desktop`：X11
主窗口、渲染和交互。 - `loom-core`：领域模块和事件协调，可先作为库。 -
`loom-worker`：独立任务执行进程，后续按任务类型扩展。 -
`loom-cli`：诊断和管理入口，可后续实现。

Brain 可先作为 `loom-core`
中独立线程/组件运行，但接口必须允许未来独立进程化。Worker 与桌面 UI
的生命周期应隔离。

## 5. 统一事件信封

建议事件字段： - `event_id`：唯一 ID。 - `event_type`：稳定类型名。 -
`schema_version`：事件结构版本。 - `occurred_at`：事件发生时间。 -
`observed_at`：系统观察时间。 - `source_id`：来源模块/对象。 -
`correlation_id`：关联用户请求或任务。 -
`causation_id`：导致该事件的前一事件。 - `payload`：版本化内容。 -
`severity`：信息、警告、错误、严重。

事件应可持久化和重放。事件处理器必须考虑重复投递，采用幂等处理。

## 6. 稳定接口约定

每个模块至少定义： - 初始化与关闭。 - 健康状态。 - 输入命令/请求。 -
输出事件。 - 错误模型。 - 超时与取消语义。 - 配置项。 - 日志类别。 -
单元与集成测试入口。

## 7. 线程模型

不要让 X11 UI 线程被文件扫描、模型请求、数据库长事务或任务执行阻塞。X11
事件和 UI
状态更新应由明确线程/事件循环管理。跨线程传递不可变消息或受控数据，不共享未保护的可变对象。

## 8. P9-P11 运行时闭环

当前实现使用单一 `ApplicationRuntime` 作为 `EventBus` 所有者：

```text
ApplicationRuntime
  -> EventBus
       -> EventStore
       -> StateCollector
            -> Brain
```

`SessionRuntime` 通过依赖注入把同一总线交给持久化、状态采集和 Brain。
`EventStore` 在写入 SQLite 后发布到总线；`StateCollector` 订阅总线并维护
应用、任务、Worker、对象、显示器和桌面状态快照。

任务执行链：

```text
Brain -> Task -> Approval -> Scheduler -> WorkerRegistry -> Worker
```

应用执行链：

```text
ApplicationWorker -> ApplicationRegistry -> ApplicationAdapter
  -> X11 Reparenting -> Desktop Central Region
```

`ApplicationWorker` 必须通过 `ApplicationRegistry::perform()` 进入应用
管理体系，不允许直接操作任意进程。按应用 ID 精确关闭由
`LoomDesktop::close_embedded_application()` 完成。
