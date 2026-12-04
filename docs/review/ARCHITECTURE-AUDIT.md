# Loom 技术审查报告（Architecture Audit）

审查角色：独立首席架构审查（Principal Architect / Technical Auditor）
审查性质：只读审查，未修改任何源码、架构文档、任务定义或 Git 历史。
审查时间：2026-12-01
审查范围：项目完整性、总体架构、X11/图形、Brain、对象/时间/工作流、原生文件编辑、
Task/调度、持久化与恢复、安全，以及工程成熟度、阶段划分与验收缺口。

## 0. 审查结论速览

- 项目处于 **分阶段实施中的早期阶段**：已建成 12 个领域模块 + 桌面 shell + 一批可运行原型/工具，
  `ninja` 全量构建与 `ctest` 11/11 全部通过（含新增 `task_store`）。
- 文档体系（README、CLAUDE.md、AGENT.md、`docs/01`~`14`、`tasks/P0`~`P7`、`docs/validation`）
  整体自洽、有验收标准与验证日志；但**文档描述的产品范围与实际运行产品不完全一致**，
  若干文档级要求未落地为可运行实现。
- 关键架构风险集中在：**主桌面入口尚未接入 Brain/Interaction/Object/Task 等核心协调域**、
  **组合引擎与 Spatial 视图未实现**（与产品原则冲突）、**Schema 迁移策略缺失**、
  **多项技术验证受本机环境限制（标记为 NOT VERIFIED）**。
- 无 P0 级“阻塞进入下一阶段”的正确性/安全硬缺陷；最高风险为 P1 级“产品边界与原则未闭合”。

## 1. 工程成熟度评分

评分说明：文档设计完成度与实际代码完成度分开评估；实际代码按当前可验证证据评分；
无实际证据的项明确标注 `NOT VERIFIED`。

| 维度 | 评分 | 依据摘要 |
|---|---|---|
| 产品定义 | 82 | README + `docs/01`~`14` + `tasks` 边界清晰，但部分范围（Spatial、组合全套、多视图统一）只存在于文档 |
| 总体架构 | 68 | 分层与依赖方向清晰、禁止循环依赖的约束明确；但主桌面入口未装配核心协调域，组合/时间视图偏薄 |
| 模块边界 | 70 | 各模块职责基本清晰、依赖方向无环；但稳定接口约定（健康/诊断/测试入口）未全模块落地，部分模块职责边界偏粗 |
| X11 技术路线 | 62 | Xlib 路线、重父化、焦点已验证（xterm/Emacs/mpv）；缺少键盘/鼠标输入转发、WM 会话发现、多屏/输入法实测、VSync 绝对断言 |
| Brain 设计 | 72 | 第一版范围与边界（不执行业务、模型仅建议）符合文档；事件持久化、巡检、恢复基本落地；但未接入主桌面入口 |
| 对象模型 | 70 | 身份、Box、标签、规则、搜索、扫描真实可用；但 Box 依赖索引、NFS 未实测、关系模型偏基础 |
| 时间与工作流 | 55 | Timeline Live/History 基础可用；工作流图仅含校验与 copy/Reference，branch/merge/weave/braid/prune 未实现，与 `docs/08` 不符 |
| 原生文件编辑 | 58 | 仅实现 Markdown 子集解析 + 文档模型 + 冲突检测 + 安全写回；Shell/C++/iptables 等未实现，与 `docs/10` 雄心不符 |
| Task/Scheduler | 74 | 状态机、状态校验、检查点、依赖调度、Worker Pool、重启恢复（RecoveryRequired）真实可验证 |
| 持久化 | 66 | SQLite/WAL、事件关联字段、任务检查点、Schema 列迁移已落地；但**无正式 schema 版本迁移策略**、无快照/备份恢复 |
| 安全设计 | 62 | 权限范围模型、Operation 幂等、远程安全授权/取消规则、模型仅建议边界有实现；但凭据管理/审计日志未落地 |
| 工程化和测试 | 70 | 构建与 11 个测试通过、验证报告+日志+依赖清单齐全；但部分关键集成测试缺失、无 ADR、Release 构建 `NDEBUG` 影响测试断言 |
| 当前实际实现 | 64 | 桌面 shell + 12 模块库 + 各域 CLI 可用；但主产品入口未集成核心协调域，尚不是“统一操作整个工作空间”的完整产品 |

## 2. 当前真实完成度

### 2.1 已可验证（有证据）
- 构建：`CMake` + Ninja 全量构建通过（`build/`，`ninja` 可重复编译）。
- 测试：`ctest` 11/11 通过（event_bus、event_store、task_store、desktop、graphics、task_state_machine、
  interaction、object、scheduler、editor、integration）。
- X11 嵌入：`reparent-test` 实测 xterm 成为 host 子窗口（窗口树证据）；Emacs/mpv 已测，xterm 基础嵌入可启动可退出。
- 领域模块：Task 状态机与检查点、Scheduler/Worker Pool/恢复、Object 发现与 Box、Editor Markdown/文档模型/冲突/安全写回、
  Interaction Operation/命令解析、Brain 第一版（submit/ask/answer/consult/patrol/持久化恢复）、Persistence 关联字段与检查点。
- 验证证据：`docs/validation/` 下 P0~P7 报告 + 原始日志 + `DEPENDENCIES.md`；关键行为有测试或日志支撑。

### 2.2 部分完成 / 受环境限制（NOT VERIFIED）
- 模型网关**成功响应路径**：沙箱阻断本机 TCP 回环，仅验证“模型不可用时系统继续运行”，成功路径 `NOT VERIFIED`。
- Fcitx5 候选窗自动触发：无真实合成输入（XTest 仅 fake 事件），未实测候选窗不被裁切/隐藏，`NOT VERIFIED`。
- 复杂应用兼容矩阵：GIMP/LibreOffice/Firefox 未安装且本机无 sudo，仅 xterm/Emacs/mpv 实测，完整矩阵 `NOT VERIFIED`。
- 多屏/热插拔/多 DPI：本机单输出（HDMI-1 1920x1080@60），一主多从仅 RandR 枚举层，热插拔 `NOT VERIFIED`。
- 输入法候选窗、X11 键盘/鼠标/真实输入转发：未实现或未实测（`NOT VERIFIED`）。
- 网络文件系统（NFS/CIFS/FUSE）：逻辑已实现但无挂载，未实测。
- VSync/Present 绝对无撕裂：仅扩展清单与代码存在，无绝对断言，`NOT VERIFIED`。

### 2.3 文档范围 vs 实际实现（主要差距）
- `docs/08` 组合操作（Weave/Braid/Prune/Graft/Split/Merge/Fork/Branch/Collapse/Assemble）仅实现 `workflow_graph.cc`（校验）与 `workflow_ops.cc`（copy/reference）。
- `docs/10` 产品原则要求 Text/Structured/Spatial 三种视图共享可追溯源模型，代码仅有 Text/Structured，**Spatial 视图无实现**。
- `docs/12` 要求“定义 schema version 与迁移策略”，代码仅 `ensure_column` + `CREATE TABLE IF NOT EXISTS`，**无版本化迁移机制**。
- `docs/02` 建议的进程模型（`loom-session`/`loom-worker`/`loom-cli`/`loom-core`）与当前“单模块 + 各域 CLI 工具”形态不一致（属分阶段简化，但需明确边界）。

## 3. 架构优点

- **分层清晰、依赖方向明确**：Presentation/Interaction/Coordination/Domain/Execution/Infrastructure 分层（`docs/02`），
  跨模块禁止循环依赖，已验证模块依赖图无环（`src/*/CMakeLists.txt`）。
- **Brain 边界严格**：Brain 只做提案/协调/咨询/巡检，不执行业务命令、不绕过 Task/Scheduler/Worker，模型输出仅作建议（`docs/03`、`src/loom-brain/src/brain.cc`）。
- **任务事实与执行分离**：Task Engine 管状态事实（状态机、历史、检查点、幂等校验），Scheduler 管资源调度，Worker 执行（`docs/09`、`src/loom-schedule/src/scheduler.cc`、`worker_pool.cc`），边界清晰。
- **持久化策略方向正确**：SQLite 存运行状态、Git 管定义文件、大文件留文件系统；事件关联字段（`observed_at_ms`、`correlation_id`、`causation_id`）与任务检查点随 schema 策略管理（`docs/12`、`src/loom-platform/src/event_store.cc`）。
- **验证与证据纪律较好**：每阶段有报告 + 原始日志 + 验收标准（`docs/validation/P0`~`P7`），限制如实记录，未把未验证功能标为完成。

## 4. 架构缺陷

- **A-1 主桌面入口未接入核心协调域（关键职责缺失）**
  - 涉及文件：`src/loom-desktop/src/bootstrap.cc`、`src/loom-desktop/src/desktop.cc`、`tools/loom_desktop.cc`；
    对照 `tools/loom-brain.cc`、`tools/loom_objects.cc`、`tools/loom_editor.cc`、`tools/loom_schedule.cc`。
  - 问题：`SessionBootstrap` 只装配主窗口/布局/渲染/监控/嵌入 xterm，并仅创建 EventStore/QuestionStore，
  **未接入 Interaction（命令/快捷键/鼠标）、Object（发现/Box）、Task、Brain、Scheduler**。Brain/Task/Interaction/Object 目前以独立 CLI/工具形态存在。
  - 后果：文档描述的“通过 GUI、键盘、命令、自然语言统一操作整个工作环境”的产品尚未在运行产品中实现；无法据此声称完整 DE 已就绪。
  - 建议：下一阶段以“桌面装配层（Desktop Composition）/Bootstrap 装配域”把核心协调域接入主入口，或明确分阶段产品定义（模块+CLI 模式）并同步文档；接入时保持 Brain 不执行业务、Worker 生命周期与 UI 隔离。
  - 是否架构调整：是（产品装配边界需明确，建议写 ADR）。是否阻塞开发：阻塞“完整产品”验收，不阻塞各模块独立验证。

- **A-2 组合引擎与 Spatial 视图未实现，与产品原则冲突**
  - 涉及文件：`src/loom-editor/src/workflow_graph.cc`、`src/loom-editor/src/workflow_ops.cc`、`docs/08-TEMPORAL-AND-COMPOSITION.md`、`docs/10-EDITOR-AND-NATIVE-FORMATS.md`、`docs/02-ARCHITECTURE.md`。
  - 问题：`docs/08` 要求 Weave/Braid/Prune/Graft/Split/Merge/Fork/Branch/Collapse/Assemble 等结构操作与节点/端口/连接类型系统；代码仅实现 `validate_graph` 与 `copy_node`（Copy/Reference）。
    `docs/10` 原则要求 Text/Structured/Spatial 共享可追溯源模型，代码仅有 Text/Structured，Spatial 无实现。
  - 后果：架构文档无法直接指导组合/编辑功能开发；后续展开会返工设计；违反产品原则第 6 条。
  - 建议：先定 Spatial 视图的源模型抽象与最小实现（至少与文档模型对齐的共享模型层），组合操作先实现最小集（Branch/Merge 等），其余按阶段展开，并在设计前补充 ADR。
  - 是否架构调整：是（涉及视图与结构引擎的范围定义）。是否阻塞开发：非阻塞当前模块验证，阻塞“产品原则达成”的验收。

- **A-3 Schema 迁移策略缺失**
  - 涉及文件：`src/loom-platform/src/event_store.cc`、`src/loom-task/src/task_store.cc`、`src/loom-platform/src/question_store.cc`、`src/loom-object/src/object_store.cc`、`docs/12-PERSISTENCE.md`。
  - 问题：`docs/12` 要求“定义 schema version 与迁移策略”；代码仅用 `ensure_column`（事件字段）与 `CREATE TABLE IF NOT EXISTS`（检查点表），无版本化迁移检查/执行机制。
  - 后果：旧库结构升级缺乏可控迁移路径，可能破坏恢复一致性；与持久化约束要求不符。
  - 建议：引入 schema 版本检查 + 增量迁移（如 `schema_migrations` 表或版本守卫），或明确“各 store 表为固定 schema、新增字段用 ensure_column 作为既定策略”，并在文档固化。
  - 是否架构调整：是（持久化设计需明确约束）。是否阻塞开发：中（不阻塞当前构建，阻塞持久化完整性验收）。

## 5. 技术风险

- **X11 嵌入的输入与发现能力不足**：当前只实现了重父化/映射/焦点同步/退出清理（xterm 路径），无键盘/鼠标输入转发、无 WM 会话的窗口发现（`WindowDiscoverer` 仅枚举 root 直接子窗口，有 WM 时无法发现 frame 下应用，`docs/05` 已注明需升级）。可能导致多进程/复杂应用嵌入后交互缺失。风险等级：中。建议：补 XInput2/键盘鼠标转发、升级发现为 `_NET_CLIENT_LIST`/WM frame 解析（P1 未完成项）。
- **复杂应用系统性兼容未验证**：Emacs 已测，GIMP/LibreOffice/Firefox/Chromium 未安装，无法验证多进程、菜单、视频、override-redirect/transient 等（`docs/05` 兼容性矩阵要求）。风险等级：高（对本机用户不可用性影响大）。建议：在目标环境补测矩阵，未测项按“未验证”标注，不冒充兼容。
- **模型咨询路径未实测**：模型网关成功路径在沙箱受限，成功/降级之外的语义路径 `NOT VERIFIED`。风险等级：中。建议：用户配置本地模型后补测成功路径与错误降级。
- **多屏/热插拔未实测**：一主多从角色模型已实现，但热插拔与分辨率变化仅 RandR 枚举，无切换逻辑（`docs/04` 要求支持热插拔/多 DPI）。风险等级：中（当前单屏环境下不阻塞，多屏用户会受限）。建议：硬件可用后补热插拔/分辨率/DPI 测试与角色切换。
- **数据库显示完成、Worker 实际仍在执行的风险**：当前 Scheduler/Worker 为进程级池，任务状态持久化 + 重启恢复 `RecoveryRequired` 的设计可缓解；但缺少 Worker 进程级崩溃/外部应用异常的强制恢复演练（`docs/12` 要求）。风险等级：中。建议：补充进程崩溃、外部应用异常退出的故障注入/恢复测试。
- **安全风险（早期）**：权限当前为“handler 内判定 + Operation 幂等”，无全局强制权限执行；凭据管理、审计日志未落地（`docs/14`）。风险等级：中（早期阶段可接受，但需按高风险操作清单逐步落地）。

## 6. 模块完整性分析

| 模块 | 职责清晰性 | 输入/输出明确性 | 边界/依赖 | 生命周期与恢复 | 测试 | 状态评价 |
|---|---|---|---|---|---|---|
| Desktop Core | 明确（统一主窗口/布局/嵌入） | 基本明确 | 依赖 x11/platform/graphics，无环 | 有启动/关闭/安全清理 | 有 ctest（test_desktop） | 已完成 |
| Graphics and Scene | 基本明确 | 基本明确（区域/渲染/帧统计/角色/监控） | 依赖 x11，无环 | 后台线程有停止/join | 有 ctest（test_graphics） | 已完成 |
| Interaction | 基本明确（Operation/命令/快捷键） | 基本明确（Operation 字段有定义） | 无依赖，无环 | 引擎无生命周期细节 | 有 ctest（test_interaction） | 已完成（引擎层） |
| Loom Brain | 明确 | 基本明确 | 依赖 platform/task/interaction，无环 | 有 patrol 启停/析构停止 | 有 ctest（test_brain） | 已完成（第一版，未入产品入口） |
| Object Engine | 基本明确 | 基本明确 | 依赖 SQLite | 有扫描/去重/重命名处理 | 有 ctest（test_object） | 已完成 |
| Temporal Engine | 基本明确（时间维度+Timeline） | 基本明确 | 依赖 EventStore | Live/History 视图 | 有 ctest（test_scheduler 内含 timeline） | 部分（回放/快照缺失） |
| Task Engine | 明确 | 明确 | 无外部依赖，无环 | 状态机/检查点/重启恢复 | 有 ctest（test_task_store） | 已完成 |
| Production Scheduler | 基本明确 | 明确（Entry/Worker/Result） | 依赖 task/platform，无环 | 有恢复协调（RecoveryRequired） | 有 ctest（test_scheduler） | 已完成 |
| Editor Engine | 基本明确 | 基本明确（Parser/Document/冲突/安全写回） | 依赖 object/platform | 有安全写回/失败保留 | 有 ctest（test_editor） | 部分（Spatial 缺失） |
| Composition Engine | 基本明确（有类型系统） | 部分明确 | 依赖 editor，无环 | 无分支/合并生命周期 | 仅 workflow 校验测试 | 未完成（仅校验+copy） |
| Application Integration | 部分明确 | 部分明确（Adapter 接口有定义） | 依赖 platform/schedule | 无实现验证 | 有 ctest（test_integration 为安全/服务探测） | 未完成（仅接口+探测） |
| Persistence | 明确 | 明确（SQLite 表） | 无环 | 无备份/恢复/迁移机制 | 有 ctest（event_store/task_store） | 部分（迁移/备份缺失） |
| Platform Layer | 基本明确（Linux 后端抽象） | 基本明确 | 不依赖上层，无环 | 启动/退出 | 间接（构建依赖） | 基本完成（未来 FreeBSD 待验证） |

注：模块化单体与独立进程划分——当前采用模块化单体（符合 `docs/02` 初期策略），Brain 可随接口独立线程/进程化（未来），Worker 独立进程形态未实现（`docs/02` 预留）。这一划分合理，但需在文档中明确“产品装配 vs 进程模型”边界。

## 7. 工程化问题

- **E-1 测试计数与文档过期**：`docs/validation/XP-VALIDATION.md` 记录“ctest suite 10/10 PASS”，当前已 11 个测试（`test_task_store` 新增），且该文档早于本次提交；`P2` 报告早期计数随阶段变化属历史正常，但 `XP-VALIDATION` 需随任务更新。
- **E-2 缺少 ADR**：`CLAUDE.md` 要求设计冲突先写 `docs/adr/NNNN`；P0 报告已记录 Xlib/XCB、重父化等技术决策，但未以 ADR 形式沉淀；当前无 `docs/adr` 目录。
- **E-3 Release 构建 `NDEBUG` 影响测试断言**：`build` 使用 `-O3 -DNDEBUG`，`test_task_store` 原依赖 `assert`（本次审查时已修复为显式 open 检查）。建议测试避免依赖 `NDEBUG` 断言（用显式错误检查），或在构建策略中固定。
- **E-4 稳定接口约定未全模块落地**：`docs/02` 要求每模块定义初始化/关闭、健康状态、错误模型、超时与取消、配置、日志类别、测试入口；多数模块只实现核心接口，部分模块（Composition、Scheduler 状态推进、Integration Adapter）缺健康/诊断接口。
- **E-5 依赖评估不完整**：`DEPENDENCIES.md` 仅覆盖 P0 实际使用依赖；CMake 对 P1+ 依赖（Cairo/Pango/rsvg/XRANDR/SQLite/curl 等）直接 `REQUIRED` 引入，缺乏逐依赖的许可证/维护状态/替代方案复核（`CLAUDE.md` 第 7 节要求）。

## 8. 测试和验收缺口

已存在且通过：Task 状态机与检查点、事件存储、Task/Scheduler（含恢复/timeline/GPU 探测）、对象、Editor、Integration（安全/服务探测）、Interaction、Desktop、Graphics、Brain。

缺口（按重要性）：
- **T-1 关键集成测试缺失**：X11 嵌入的 focus/键盘/鼠标与 WM 会话发现、事件关联字段（`correlation_id`/`causation_id`）持久化、问题 deadline 过期/过期、object 扫描 NFS、Scheduler 进程级崩溃恢复、事件快照/备份恢复、多屏热插拔——均无对应测试（或仅工具/日志验证）。
- **T-2 模型/输入法验证缺口**：模型成功路径、fcitx5 候选窗、复杂 GUI 矩阵均受环境限制，标记 `NOT VERIFIED`，需外部环境补测。
- **T-3 验收证据完整性**：P0.3/P0.4/P0.5/P0.6/P0.7 的验收仍含“未安装/无法实测”项，`tasks/P0` 停止条件与证据需随环境变化更新；P1~P7 验收证据基本齐全，但 `XP-VALIDATION` 未同步。
- **T-4 产品级验收**：目前无“完整产品可启动运行 + 核心功能闭环”的验收证据（主桌面未接入 Brain/Interaction/Object），`tasks/P1/P3/P7` 验收中相关集成项未在运行产品中被覆盖。

## 9. 问题列表（分级）

> 编号：A-1/A-2/A-3 为架构问题；E-1~E-5 为工程化问题；T-1~T-4 为验收/测试缺口。

### P1（严重架构缺陷或高风险技术问题）
- **A-1 主桌面入口未接入核心协调域（关键职责缺失）**
  - 描述：`SessionBootstrap`/`loom-desktop` 仅装配桌面 shell 与基础持久化，未接入 Interaction/Object/Task/Brain/Scheduler；Brain 等域仅以 CLI/工具存在。
  - 涉及文件：`src/loom-desktop/src/bootstrap.cc`、`src/loom-desktop/src/desktop.cc`、`tools/loom_desktop.cc`、对照 `tools/loom-brain.cc`。
  - 为什么是问题：违反产品目标（统一操作整个工作环境）与 `docs/02` 的协调/域划分；产品边界与实现不一致。
  - 后果：无法验证产品级闭环；文档无法直接指导产品实现；可能被误判为“完整 DE 已就绪”。
  - 建议：增加桌面装配层（Bootstrap 或 Desktop Composition），按域接入 Brain/Interaction/Object/Task/Scheduler，保持 Brain 不执行业务、Worker 生命周期隔离；或明确分阶段产品定义。
  - 是否架构调整：是（产品装配边界，建议 ADR）。是否阻塞开发：阻塞“完整产品”验收，不阻塞模块独立验证。
- **A-2 组合引擎与 Spatial 视图未实现，与产品原则冲突**
  - 描述：`docs/08` 的组合操作（weave/braid/prune/...）与 `docs/10` 的 Spatial 视图均未实现，代码仅 workflow 校验 + copy/reference、Text/Structured 视图。
  - 涉及文件：`src/loom-editor/src/workflow_graph.cc`、`src/loom-editor/src/workflow_ops.cc`、`docs/08-TEMPORAL-AND-COMPOSITION.md`、`docs/10-EDITOR-AND-NATIVE-FORMATS.md`。
  - 为什么是问题：直接违反产品原则第 6 条（三种视图共享源模型）与 `docs/08` 结构操作要求；架构文档无法指导实现。
  - 后果：后续编辑/组合展开返工；产品原则验收不达标。
  - 建议：先定 Spatial 视图共享源模型抽象，组合操作先实现最小集（Branch/Merge 等），范围超出时按阶段展开并先写 ADR。
  - 是否架构调整：是。是否阻塞开发：非阻塞模块独立验证，阻塞产品原则达成。
- **A-3 Schema 迁移策略缺失**
  - 描述：`docs/12` 要求定义 schema version 与迁移策略；代码仅 `ensure_column` + `CREATE TABLE IF NOT EXISTS`，无版本化迁移机制。
  - 涉及文件：`src/loom-platform/src/event_store.cc`、`src/loom-task/src/task_store.cc`、`docs/12-PERSISTENCE.md`。
  - 为什么是问题：破坏持久化恢复的可靠性要求；旧库升级不可控。
  - 后果：结构升级可能破坏恢复一致性；与文档约束不符。
  - 建议：引入 schema 版本检查 + 增量迁移，或明确“固定 schema + ensure_column”为既定策略并写入文档。
  - 是否架构调整：是。是否阻塞开发：中。

### P2（重要工程缺陷）
- **E-1 XP-VALIDATION 测试计数过期、无 ADR**：`docs/validation/XP-VALIDATION.md` 记录 10/10 与当前 11 个测试不符；CLAUDE 要求设计冲突先写 ADR，当前无 `docs/adr`。
  - 涉及文件：`docs/validation/XP-VALIDATION.md`、`CLAUDE.md`。
  - 后果：验收证据与实现不一致，误导后续验收判断。
  - 建议：更新 `XP-VALIDATION` 计数；为 Xlib/XCB、重父化、嵌入等设计决策补 ADR。
- **E-2 Release 构建 `NDEBUG` 影响测试断言**：测试依赖 `assert`，在 Release（`-DNDEBUG`）下被编译掉（本次审查已在 `test_task_store` 修复）。
  - 涉及文件：`tests/test_task_store.cc`（历史）、`build/CMakeCache`（构建配置）。
  - 后果：测试可能“假通过/漏失败”。
  - 建议：测试使用显式错误检查而非 `assert`；或构建策略固定测试断言。
- **E-3 稳定接口约定与依赖复核不完整**：`docs/02` 的稳定接口约定未全模块落地；`DEPENDENCIES.md` 仅 P0 依赖，P1+ 依赖缺少许可证/替代方案复核。
  - 涉及文件：`docs/02-ARCHITECTURE.md`、`docs/validation/DEPENDENCIES.md`、`src/*/CMakeLists.txt`。
  - 后果：后续模块扩展时边界与依赖风险不可控。
  - 建议：按模块补齐健康/诊断/测试入口约定；补全依赖审计清单。
- **E-4 关键集成测试缺失（测试缺口入口）**：X11 嵌入交互、事件关联持久化、问题过期、NFS 扫描、进程级恢复、备份恢复无测试。
  - 涉及文件：`tests/CMakeLists.txt`、`src/loom-x11`、`src/loom-platform`、`src/loom-schedule`。
  - 后果：高风险路径仅有日志/工具验证，缺少可复现断言。
  - 建议：按 `docs/12`/`docs/14` 要求补关键集成与故障注入测试。

### P3（一般改进建议）
- **T-1 环境受限验证需外部补测**：模型网关成功路径、fcitx5 候选窗、复杂 GUI 矩阵、多屏热插拔、NFS 均 `NOT VERIFIED`，需在目标环境补测后更新证据。
  - 涉及文件：`docs/validation/P0-REPORT.md`、`docs/validation/XP-VALIDATION.md`、`tasks/P0-TECHNICAL-VALIDATION.md`。
  - 建议：明确补测清单与责任，未测项保持 `NOT VERIFIED`。
- **S-1 事件总线持久化边界**：EventBus 为内存去重队列，持久化由 `Brain::persist`/EventStore 承担，未定义统一“事件持久化与重放入口”。
  - 涉及文件：`src/loom-platform/src/event_bus.cc`、`src/loom-brain/src/brain.cc`、`docs/02-ARCHITECTURE.md`。
  - 建议：明确 EventBus（分发/去重）与 EventStore（持久化/重放）边界，补事件重放测试。
- **S-2 安全凭据与审计未落地**：`docs/14` 要求凭据存储接口与审计记录，代码无凭据管理、审计日志。
  - 涉及文件：`docs/14-SECURITY-AND-RECOVERY.md`、`src/loom-integration/src/remote_security.cc`。
  - 建议：预留安全凭据存储接口，高风险操作补审计记录。
- **S-3 安全写回对硬链接的顾虑**：`safe_writer` 使用 `rename`（会替换 inode），对硬链接文件不安全（`docs/10` 已提示）。
  - 涉及文件：`src/loom-editor/src/safe_writer.cc`、`docs/10-EDITOR-AND-NATIVE-FORMATS.md`。
  - 建议：安全写回按文件类型设计（检测硬链接/保留 inode 或提供显式策略）。
- **S-4 进程模型与文档不完全一致**：`docs/02` 建议 `loom-session`/`loom-worker`/`loom-cli`，当前为单模块 + 各域 CLI 工具。
  - 涉及文件：`docs/02-ARCHITECTURE.md`、`tools/`。
  - 建议：明确“初期模块化单体 + 后续 Worker 进程化”的边界并文档化。

## 10. 推荐的开发顺序

1. **先闭合 P1 架构边界（阻塞性）**：实现主桌面装配层，接入 Brain/Interaction/Object/Task/Scheduler（A-1）；组合与 Spatial 先定接口与最小实现（A-2）。
2. **补持久化完整性**：落地 Schema 版本迁移策略（A-3），补事件重放/快照/备份恢复（T-4/E-4）。
3. **补关键集成与故障注入测试**：X11 嵌入交互、事件关联持久化、问题过期、NFS、进程级恢复（E-4/T-1）。
4. **补环境受限验证**：在目标环境补模型网关成功路径、fcitx5 候选窗、复杂 GUI 矩阵、多屏热插拔（T-1）。
5. **完善工程化**：更新验收文档计数、补 ADR、补全稳定接口与依赖审计（E-1/E-2/E-3）、安全凭据与审计（S-2）、安全写回策略（S-3）。
6. **按阶段推进产品功能**：Spatial 视图、组合全套操作、原生多格式编辑（Shell/C++/iptables 等，按 `docs/10` 渐进），保持“先验证再实现”。

## 11. 下一阶段进入条件

满足以下条件方可进入“完整产品”阶段：
1. 主桌面入口接入核心协调域（或已文档化分阶段产品定义），产品级闭环可验证（A-1 关闭）。
2. 组合引擎与 Spatial 视图达到可运行范围（至少最小集），产品原则第 6 条有实现证据（A-2 关闭）。
3. Schema 迁移策略落地并验证（A-3 关闭）。
4. `ctest` 全量通过，且关键集成/故障注入测试补齐（E-4/T-1 关闭）。
5. 文档与实现一致：`XP-VALIDATION` 计数更新、ADR 补充、依赖/接口约定补全（E-1/E-2/E-3 关闭）。
6. 受环境限制的验证（模型成功路径、输入法候选窗、复杂 GUI、多屏）在目标环境补测并更新证据，或明确排除项。

## 12. 需要用户决定的架构问题

以下问题属于架构范围决策，建议用户明确后按 ADR 执行，避免擅自改写项目原则：
1. **主桌面集成范围**：是否下一阶段把 Brain/Interaction/Object/Task 接入主桌面入口，还是坚持“分阶段（模块 + CLI）+ 明确产品就绪定义”？
2. **Spatial 视图优先级**：本期先实现 Spatial 共享源模型最小集，还是先推迟（产品原则第 6 条需有实现证据）。
3. **组合操作范围**：先实现最小集（Branch/Merge 等）还是按 `docs/08` 全套展开（Weave/Braid/Prune/Graft 等）。
4. **Schema 迁移策略**：采用“固定 schema + ensure_column”既定策略，还是引入 schema 版本迁移机制（影响持久化设计）。
5. **X11 发现策略**：`WindowDiscoverer` 是否升级为 `_NET_CLIENT_LIST`/WM frame 解析（影响复杂应用嵌入）。
6. **渲染路线**：是否在当前 2D Cairo 路径基础上，先不引入 GLX/EGL（保持验证成本可控）。

---

附：审查纪律说明
- 本次审查只读，未修改任何源码、架构文档、任务定义或 Git 历史；新增文件仅为本报告与路线图。
- 未验证项一律标记 `NOT VERIFIED`，未以推测替代实际测试结果。
- 发现本地工作区未提交修改时予以保留（审查前工作区已由提交完成，审查期间无新增未提交改动）。
