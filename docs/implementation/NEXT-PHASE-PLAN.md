# Loom 下一阶段实施计划（Next-Phase Implementation Plan）

日期：2026-12-01
依据：`docs/review/ARCHITECTURE-AUDIT.md`、`docs/review/RECOMMENDED-ROADMAP.md`、
六份架构决策（`docs/adr/0001`~`0006`，当前为 Proposed，待用户逐份确认后转 Accepted）。
性质：仅架构设计与实施规划，不修改现有源码、不删除现有文档、不修改 Git 历史、不自动提交。

## 0. 已确认决策（2026-12-01 用户确认后采纳）

1. 六份 ADR 已起草并实现对应实施代码/文档，当前保持 Proposed 状态，待用户逐份确认核心决策后转 Accepted。
2. 装配层归属：独立 `loom-runtime` 模块（ADR-001）。
3. `RuntimeModule` 注册方式：启动配置回调注册（ADR-001）。
4. Schema 迁移版本基线：平台层统一维护（ADR-004）。
5. Merge 冲突默认策略：产生冲突记录并等待用户确认，不自动合并（ADR-003）。
6. 有 WM 候选选择策略：类名/pid 匹配应用标识优先（ADR-005）。
7. GPU 触发条件与策略：当前不引入 GLX/EGL，按 ADR-006 触发条件迁移（ADR-006）。

## 1. 模块依赖变化（本阶段 ADR 的依赖影响）
## 1. 模块依赖变化（本阶段 ADR 的依赖影响）

| 变更 | 影响模块 | 依赖变化 | 说明 |
|---|---|---|---|
| ADR-001 统一运行时装配层 | 新增 `loom-runtime`；扩展 `loom-desktop`（bootstrap/装配） | 新增 `loom-runtime`，依赖平台 EventBus + 领域模块公开接口（只依赖接口）；领域模块不反向依赖 | 保持领域模块依赖方向不变 |
| ADR-004 Schema Migration | 扩展 `loom-platform`（新增迁移机制）+ 四类 store（EventStore/TaskStore/QuestionStore/ObjectStore） | 各 store 新增迁移定义（平台迁移接口）；平台新增 `schema_migration` | 新增平台子模块，不引入新外部依赖 |
| ADR-005 X11 发现 | 扩展 `loom-x11`（WindowDiscoverer） | 仅扩展 X11 模块，依赖不变 | 不改变 ReparentEngine 接口 |
| ADR-002 Spatial Source Model | 扩展 `loom-editor` | 仅编辑器内部扩展（源模型/映射/Edit/Writer 接口），依赖 object/platform 不变 | Spatial 视图本期仅接口预留 |
| ADR-003 Composition Engine | 扩展 `loom-editor`（workflow 类型 + CompositionEngine） | 依赖 editor+platform（EventBus/history） | 不依赖 Object/Task/Scheduler |
| ADR-006 Rendering Strategy | 扩展 `loom-graphics`（渲染后端接口） | 仅接口化后端，不引入 GLX/EGL 依赖 | 当前仍 Cairo，不改变现有渲染行为 |

新增顶层模块仅 `loom-runtime`；其余均为既有模块的接口/能力扩展，不新增顶层依赖。

## 2. 架构风险（实施前需持续约束）

1. **装配层耦合风险**（ADR-001）：Runtime 与领域模块仅通过接口交互；需以接口约束、单元/集成测试约束，避免隐性耦合。
2. **Spatial 源模型复杂度风险**（ADR-002）：源模型若过度设计会阻碍现有编辑；约束为“规范模型 + 最小原生编辑”，不引入私有格式迁移。
3. **合并冲突策略风险**（ADR-003）：Merge 冲突若处理过宽会产生大量待确认事项；默认“产生冲突记录并等待用户确认，不自动合并”。
4. **Schema 迁移数据风险**（ADR-004）：迁移非幂等或破坏旧数据会致恢复不一致；约束为“事务 + 备份 + 幂等测试”，迁移只做能力增量。
5. **X11 发现误选风险**（ADR-005）：有 WM 候选多时可能误选；约束为“候选 + 归属解析 + 策略选择，不自动嵌入”，失败不静默。
6. **GPU 触发风险**（ADR-006）：未来过早触发 GPU 迁移可能引入驱动兼容风险；约束为“触发条件 + 实测验证”，本期不引入 GLX/EGL。

## 3. 实施顺序与工作分解（WBS）

> 每项给出：涉及模块、涉及文件、新增接口、依赖关系、实施步骤、测试方案、验收条件、回滚方案。

### 第 1 步：架构决策与 ADR（已完成交付，Proposed 状态）
- 涉及模块：全部（架构层）；涉及文件：`docs/adr/0001`~`0006`、`docs/implementation/NEXT-PHASE-PLAN.md`。
- 新增接口：ADR 定义接口草案；本阶段已落地对应实现代码与接口（见 `docs/adr/0001`~`0006` 与 `src/loom-runtime`、`src/loom-platform/schema_migration`、四类 store 迁移钩子等）。ADR 保持 Proposed 待用户确认后转 Accepted。
- 依赖关系：依赖 `ARCHITECTURE-AUDIT.md` 审查结论与 `RECOMMENDED-ROADMAP.md`。
- 实施步骤：已完成 6 份 ADR 起草、核心决策固化与对应实现代码；ADR 当前保持 Proposed 状态，待用户确认后逐份转 Accepted。
- 测试方案：无（架构决策阶段）。
- 验收条件：6 份 ADR 明确、与审查结论一致、均标注 Proposed 待确认；用户确认后转 Accepted。
- 回滚方案：ADR 为文档，无代码回滚；不采纳某项 ADR 时，实施步骤整体跳过该对应实现。

### 第 2 步：Application Runtime（ADR-001）
- 涉及模块：新增 `loom-runtime`；`loom-desktop`（装配）、领域模块（RuntimeModule 适配）。
- 涉及文件：`src/loom-runtime/CMakeLists.txt`、`src/loom-runtime/src/runtime.cc`、`src/loom-runtime/include/loom/runtime/runtime.h`；扩展 `src/loom-desktop/src/bootstrap.cc`、`src/loom-desktop/src/desktop.cc`。
- 新增接口：`RuntimeModule`、`RuntimeStateSnapshot`、`RuntimeEvent`、`ApplicationRuntime`、`RuntimeConfig`（见 ADR-001 接口定义）；未来 `WorkerRuntimeHandle` 占位。
- 依赖关系：`loom-runtime` 依赖平台（logging/config）、`loom-platform::EventBus`、领域模块公开接口；不进入领域模块直接依赖链；领域模块不反向依赖。
- 实施步骤：
  1. 实现 `loom-runtime` 模块（生命周期、统一状态、事件订阅、异常隔离）。
  2. 领域模块实现 `RuntimeModule` 薄适配（Interaction/Object/Task/Brain/Scheduler/EventBus 至少三个）。
  3. 装配改为经运行时（保留 bootstrap 存储/字体检查）。
  4. 预留 Worker 进程化接口。
- 测试方案：运行时单元测试（生命周期、逆序关闭、异常隔离、健康、事件）；集成测试（经运行时装配模块可初始化/查询状态/订阅事件）；验收：loom-desktop 可完成装配→统一状态→事件订阅→干净关闭，Brain 只产出提案/问题。
- 验收条件：上述测试通过，产品装配边界可验证（无 bootstrap.cc 直接放业务逻辑）。
- 回滚方案：运行时为新增装配层，领域模块不变；不采纳则移除 `loom-runtime` 与装配调用，恢复原装配形态（无侵入回滚）。

### 第 3 步：Schema Migration（ADR-004）
- 涉及模块：平台（`loom-platform`，新增迁移机制）；EventStore/TaskStore/QuestionStore/ObjectStore。
- 涉及文件：`src/loom-platform/src/schema_migration.cc` + `include/loom/platform/schema_migration.h`；各 store 迁移定义（`event_store.cc`、`task_store.cc`、`question_store.cc`、`object_store.cc`）；新增迁移测试。
- 新增接口：`MigrationDefinition`、`SchemaStore`、`schema_migrations` 迁移记录表；当前实现落地为平台命名空间自由函数 `ensure_schema_migrated`、`register_store`、`register_migrations`、`ensure_column`（`src/loom-platform/src/schema_migration.cc` + 头文件）。
- 依赖关系：迁移机制依赖平台 SQLite；各 store 提供迁移定义，依赖平台迁移接口；不引入新外部依赖；不改动现有数据语义。
- 实施步骤：
  1. 实现平台迁移引擎：版本检查、计划生成、事务迁移、备份、恢复（当前实现为自由函数；接口草案见 ADR-004）。
  2. 各 store 提供迁移定义（覆盖 ensure_column 场景与新增能力）。
  3. 各 store `open()` 增加版本守卫（启动自动迁移）。
  4. 编写迁移测试。
- 测试方案：平台层测试（版本检查、增量、幂等、失败回滚、备份恢复）；四类存储迁移测试（旧版本 DB 迁移后数据完整、重复迁移安全）。
- 验收条件：旧版本 DB 启动后自动迁移到当前版本且数据不丢；迁移失败可回滚并恢复旧状态；迁移机制版本化/事务化/幂等/备份能力齐全。
- 回滚方案：迁移只做能力增量；迁移失败事务回滚并恢复备份（`restore_backup`）；不采纳则移除迁移机制与定义，恢复现状。

### 第 4 步：X11 Window Discovery（ADR-005）
- 涉及模块：`loom-x11`。
- 涉及文件：`src/loom-x11/src/embedding.cc`（WindowDiscoverer 扩展）、`src/loom-x11/include/loom/x11/embedding.h`；兼容矩阵文档更新（`docs/05`）。
- 新增接口：`discover_mode()`、`discover(DiscoveryMode)`、`discover_application()`、`WindowInfo` 归属字段（可选）。
- 依赖关系：仅扩展 X11 模块，依赖不变；不改变 ReparentEngine 接口；不依赖上层领域模块。
- 实施步骤：
  1. 实现有 WM 发现（XGetWMInfo/EWMH 原子检测、`_NET_CLIENT_LIST`、真实父窗口解析、override-redirect 排除、属性读取复用）。
  2. 保持无 WM 基线 `discover()` 不变；实现模式降级与失败不静默。
  3. 扩展发现测试与 `docs/05` 兼容矩阵（有 WM 会话测试占位）。
- 测试方案：逻辑测试（模式检测、属性解析、候选过滤、降级）；真实 X 集成测试（有 WM/无 WM 发现、嵌入候选）；窗口失效校验。
- 验收条件：无 WM 与有 WM（EWMH/客户端列表可用与不可用）下均输出有效候选；发现失败有明确错误，嵌入与生命周期边界清晰。
- 回滚方案：移除新增发现方法，恢复现有 root 直接枚举基线；ReparentEngine 与嵌入行为不变。

### 第 5 步：端到端集成测试（ADR-001/004/005 集成验证）
- 涉及模块：`loom-runtime`（装配）、`loom-platform`（Schema Migration）、`loom-x11`（发现）、领域模块、测试。
- 涉及文件：新增端到端集成测试（`tests/` 或 `tools/` 集成测试目标）；更新各阶段验证日志。
- 新增接口：端到端场景的统一测试契约（模块装配 → 用户任务 → Brain 分析 → Interaction 确认 → Task → Scheduler → Worker → Object/Temporal 记录 → Desktop 展示）。
- 依赖关系：依赖第 2/3/4 步完成（运行时、Schema Migration、X11 发现）。
- 实施步骤：
  1. 按“用户输入任务→Brain 分析→Interaction 确认→Task 创建→Scheduler 调度→Worker 执行→Object 记录→Temporal 记录→Desktop 展示”端到端场景，编写集成测试（用测试 Worker/本地事件，不依赖真实模型与 X server 时用桩）。
  2. 验证 Schema Migration 在集成数据上的版本迁移与恢复路径。
  3. 验证 X11 发现（无 WM/有 WM 降级）与运行时装配的集成。
  4. 运行全量 `ctest`，更新验证日志。
- 测试方案：端到端集成测试（核心链路可断言：任务创建、调度执行、状态持久化、恢复标记、统一运行状态、事件订阅）；故障注入（Worker 异常 → 恢复确认）。
- 验收条件：端到端场景可运行并产生可断言结果；全量 `ctest` 通过；关键路径有集成证据。
- 回滚方案：集成测试为新增验证，不回滚实现；若实现有缺陷，按对应 ADR 的回滚方案回滚后重测。

### 第 6 步：后续 Spatial 和 Composition 实施（ADR-002/003）
- 涉及模块：`loom-editor`（Spatial/Composition）。
- 涉及文件：`src/loom-editor/src/document_model.cc`、`src/loom-editor/src/parser_adapter.h`、新增源模型/映射/Edit/Writer/CompositionEngine 实现；SpatialView 渲染骨架。
- 新增接口：`SourceModel`、`SourceMapping`、`ParserAdapter`、`EditOperation`、`Writer`、`SpatialView`（本期接口预留）、`GraphOperation`、`CompositionEngine`（见 ADR-002/003）。
- 依赖关系：ADR-002/003 仅依赖 editor+platform（EventBus），不新增顶层依赖；Spatial 与 Composition 不反向依赖编辑器。
- 实施步骤（在端到端集成测试稳定后进行）：
  1. 按 ADR-002 实现源模型/映射/Edit/Writer 骨架与外部变更检测集成。
  2. 按 ADR-003 实现最小组合操作集（Branch/Merge/Copy/Reference、可逆、冲突记录）。
  3. Spatial 视图先做渲染接口与骨架，再逐步实现（本期不要求完整 Spatial）。
  4. 为上述能力提供单元/集成测试。
- 测试方案：解析/编辑/写回测试、共享模型一致测试、组合操作可逆/幂等/冲突测试、外部变更冲突检测测试。
- 验收条件：源模型/映射/编辑/写回骨架可运行，Spatial 接口可扩展；最小组合操作集（Branch/Merge/Copy/Reference）可运行、可逆、冲突处理明确；产品原则第 6 条有实现证据。
- 回滚方案：新增内部源模型/组合能力，不迁移用户文件、不改原生写回行为；不采纳则移除相关实现，恢复现有 Markdown 编辑与 workflow 校验/copy/reference。

## 4. 下一阶段实施顺序（汇总）

1. 第 1 步 ADR（已完成，Proposed 待确认）。
2. 第 2 步 Application Runtime（新增 loom-runtime 与装配）。
3. 第 3 步 Schema Migration（平台迁移机制 + 四类 store 迁移定义）。
4. 第 4 步 X11 Window Discovery（有 WM 发现与降级）。
5. 第 5 步 端到端集成测试（装配+迁移+发现+核心链路集成）。
6. 第 6 步 Spatial 与 Composition 实施（源模型/最小组合操作）。

依赖关系：第 5 步依赖第 2/3/4 步；第 6 步依赖第 5 步稳定后进行（保证功能在集成验证稳定后展开）。

## 5. 需要用户确认的事项

对应 `docs/adr/000x` 的待确认项与审查决策，请在实施前确认：
1. **ADR 状态**：6 份 ADR 确认从 Proposed 转为 Accepted（逐份确认核心决策）。
2. **装配层归属**：Application Runtime 作为独立 `loom-runtime` 模块还是 `loom-desktop` 内装配层（ADR-001 风险项）。
3. **RuntimeModule 注册方式**：启动参数/初始化回调注册领域模块（ADR-001）。
4. **Schema 迁移版本基线**：平台层统一维护 schema 版本与迁移定义，还是各 store 自行维护（ADR-004）。
5. **合并冲突默认策略**：默认“产生冲突记录并等待用户确认，不自动合并”（ADR-003）。
6. **有 WM 候选选择策略**：按“类名/pid 匹配应用标识优先”（ADR-005）。
7. **GPU 触发条件与策略**：ADR-006 定义的 GPU 加速触发条件是否采纳（当前不引入 GLX/EGL）。
8. **Spatial 范围**：ADR-002 本阶段仅建源模型/映射/接口骨架，完整 Spatial 后续实现。

## 6. P9-P11 已完成基线（2026-12-22）

以下能力已落地并通过测试：

- Runtime EventBus 统一所有权。
- StateCollector 真实订阅和实时快照。
- WorkerRegistry 和四种任务分发。
- ApplicationRegistry、Adapter 和 X11 嵌入闭环。
- Brain -> Task -> Scheduler -> Worker -> Application Runtime -> X11 E2E。

## 7. 下一批可直接实施任务

1. 应用崩溃检测和自动恢复策略。
2. 事件 payload 从文本键值升级为结构化格式。
3. DocumentWorker 保存、编辑和冲突检查。
4. 对象 inotify 增量同步和文件移动/删除事件。
5. 输入法、剪贴板、拖放真实 X11 验证。
6. Worker 超时后的线程强制回收策略。
