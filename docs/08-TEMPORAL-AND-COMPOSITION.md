# 08 --- Temporal and Composition Engines

## 1. 时间维度

明确区分： - Planned Time：计划发生时间。 - Actual
Time：实际执行时间。 - Event Time：事件实际发生时间。 - Observation
Time：Loom 观察到事件的时间。

计划与实际必须可比较；延迟、提前、超时和偏差是可查询数据。

## 2. 时间轴

底部时间轴展示过去、现在和计划。支持缩放、回放、单步、比较快照、过滤对象、只显示变化、查看任务执行细节。

历史视图只读。从历史状态继续工作应创建分支，而不是覆盖历史。

Live、Historical、Sandbox 三种状态应明确区分。

## 3. 工作流图

Workflow 是有向图，支持： - DAG 依赖。 - 条件分支。 - 循环。 -
并行和汇合。 - 等待事件。 - 人工确认。 - 子流程。 -
错误处理、重试和补偿动作。

不能把工作流简化成单一树或一条时间线。

## 4. 结构组合

支持概念操作： - Weave：交织多条任务线。 -
Braid：组合节点形成可复用模块。 - Prune：剪除分支。 -
Graft：嫁接分支。 - Split / Merge。 - Assemble / Explode。 - Fork /
Branch。 - Collapse / Expand。

节点、端口和连接必须有类型。类型不匹配应明确提示。

## 5. 视觉与逻辑分离

拖动、缩放、旋转、折叠空间视图，不得偷偷改变工作流逻辑。只有显式结构操作才能修改
Workflow Graph。

模块复用模式应区分： - Copy：复制定义。 - Reference：引用共享模块。 -
Fork：从版本分叉后独立演进。

模块包含接口、参数、依赖、测试、资源引用和版本。

## 6. 多媒体端口

预留类型：
Image、ImageSet、Video、VideoStream、Audio、AudioStream、Text、Document、Model、Tensor、Dataset、File、Directory。

端口类型和数据契约应版本化，不能只依赖 UI 标签。
