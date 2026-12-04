# ADR-001: Application Runtime（统一桌面运行时装配层）

Status: Proposed（2026-12-01；采纳推荐决策，实施计划见 docs/implementation/NEXT-PHASE-PLAN.md）

日期：2026-12-01
关联审查：`docs/review/ARCHITECTURE-AUDIT.md`（A-1：主桌面入口未接入核心协调域）

## 1. 背景

当前 `SessionBootstrap` / `loom-desktop`（`src/loom-desktop/src/bootstrap.cc`、`desktop.cc`）
只装配桌面 shell（主窗口、布局、渲染、嵌入、监控），并仅创建 EventStore/QuestionStore；
Brain、Interaction、Object、Task、Scheduler 目前以独立 CLI/工具形态存在，
无法形成“统一操作整个工作环境”的运行产品（审查问题 A-1）。

目标：建立统一的桌面运行时装配层，在保持领域模块依赖方向、Brain 不执行业务、
并为未来进程化预留接口的前提下，管理模块初始化/关闭/生命周期、模块间事件订阅与统一运行状态。

## 2. 决策

新增统一的 `loom-runtime`（Application Runtime）装配层，作为桌面启动路径上的装配边界：

1. **装配职责**：运行时只负责“装配与协调”，不把业务逻辑放入 `bootstrap.cc`。
   运行时持有领域模块句柄（接口指针），负责模块初始化、关闭、生命周期编排、
   模块事件订阅与统一运行状态查询。
2. **依赖方向保持**：运行时通过领域模块公开接口（不是内部数据结构）依赖领域模块；
   运行时本身不反向依赖各业务模块的内部实现，禁止运行时与领域模块形成循环依赖。
   领域模块的依赖方向维持现有 `src/*/CMakeLists.txt`。
3. **事件订阅**：运行时订阅领域模块事件（经平台 `EventBus`），统一输出运行时事件
   （`RuntimeEvent`：类型、状态、模块、来源、时间、错误），供桌面展示与诊断使用。
4. **统一运行状态**：运行时提供 `RuntimeState`（模块健康、订阅集合、运行状态、
   事件计数/最新事件、未决操作、恢复标记），桌面/诊断入口可查询。
5. **Brain 边界**：运行时不得让 Brain 直接执行业务任务；Brain 只能通过
   Task/Scheduler 接口创建任务提案、发布任务，业务执行仍由 Scheduler/Worker 负责。
6. **进程化预留**：运行时为未来进程化预留接口（`RuntimeHandle` / Worker 进程协议），
   当前为库内装配，后续可切换为进程/线程化而不改变运行状态契约。

## 3. 接口设计（新增）

``` text
class RuntimeModule {          // 领域模块生命周期接口（领域模块适配）
  Init(*context) -> InitResult;    // 初始化（依赖注入）
  Close() -> CloseResult;         // 关闭（按逆序释放）
  Health() -> ModuleHealth;       // 健康状态
  Subscribe(ModuleEventHandler);  // 模块事件订阅
  QueryRuntimeState() -> RuntimeStateSnapshot;
};

struct RuntimeStateSnapshot {
  std::map<std::string, ModuleHealth> modules;
  std::set<std::string> subscriptions;
  std::string last_error;
  int event_count;
};

struct RuntimeEvent {           // 统一运行时事件
  std::string type; std::string module; std::string detail; int64_t seq;
  std::optional<RuntimeError> error;
};

class ApplicationRuntime {
  RuntimeConfig config;          // 日志、存储目录、调度参数等
  std::vector<std::unique_ptr<RuntimeModule>> modules;
  RuntimeStateSnapshot state;
public:
  ApplicationRuntime(const RuntimeConfig& config);
  ~ApplicationRuntime();                      // 按逆序关闭模块
  bool start();                              // 初始化/启动（失败可诊断）
  bool stop();                               // 关闭/停止
  RuntimeStateSnapshot state() const;
  void record_event(RuntimeEvent event);
  bool health_ok() const;                     // 统一运行状态健康
  // 进程化预留（当前未启用，接口可演进）
  using WorkerRuntimeHandle = std::function<void()>;  // Worker 生命周期占位
};
```

运行时与领域模块的装配方式：`ApplicationRuntime` 持有 `RuntimeModule` 接口句柄；
领域模块向运行时注册自身为 `RuntimeModule`（通过启动参数/初始化回调），不修改领域模块内部实现。

## 4. 实施步骤

1. 新增 `loom-runtime` 模块：`src/loom-runtime/CMakeLists.txt`、`include/loom/runtime/runtime.h`、`src/runtime.cc`
   （`RuntimeModule` 接口、`ApplicationRuntime`、`RuntimeState`、`RuntimeEvent`、错误模型）。
2. 实现运行时：`init/close/health/订阅/统一状态`，按模块逆序关闭，异常隔离（单个模块失败不中断整体关闭）。
3. 将 `SessionBootstrap`/`loom-desktop` 的装配改为经 `ApplicationRuntime`：
   保留 `bootstrap` 的存储与字体检查等初始化，模块装配委托运行时。
4. 为每个核心领域模块（Interaction/Object/Task/Brain/Scheduler/EventBus）实现 `RuntimeModule` 适配（薄适配，仅转发接口行为）。
5. 为未来进程化预留 `RuntimeHandle`/Worker 生命周期占位（当前仅接口声明）。

## 5. 依赖关系

- 运行时依赖：平台（logging/config）、`loom-platform::EventBus`、领域模块公开接口（只依赖接口，不依赖内部结构）。
- 领域模块依赖运行时：无（反向不依赖，避免循环）。
- 新增模块 `loom-runtime` 位于装配层，不进入领域模块的 `CMakeLists` 直接依赖链，保持领域模块独立性。

## 6. 测试方案

- 单元测试：`ApplicationRuntime` 模块生命周期（启动/关闭顺序、异常隔离、健康状态、事件记录）。
- 集成测试：经运行时装配的领域模块（Interaction/Object/Task/Brain 至少一个）可初始化、可查询统一状态、事件可订阅。
- 验收条件：运行时装配后，`loom-desktop` 可完成“模块装配 → 统一状态 → 事件订阅 → 干净关闭”；
  Brain 通过运行时仍只产出任务提案/用户问题，不执行业务命令。

## 7. 回滚方案

- 运行时为新增装配层，领域模块不改动：若运行时方案不采纳，回滚即移除 `loom-runtime` 模块与装配调用，
  恢复原有 `SessionBootstrap` 直接装配形态。
- 运行时与领域模块仅通过接口交互，无内部结构耦合，可无侵入回滚。

## 8. 非目标

- 不实现 Worker 独立进程化运行时（仅预留接口）。
- 不修改领域模块的业务逻辑或内部数据结构。
- 不改变领域模块间的现有依赖方向。

## 9. 风险与需要用户确认

- 风险：新增装配层可能引入“装配与领域逻辑耦合”的隐性边界，需以接口约束和测试约束约束（见上）。
- 需用户确认：装配层模块归属（建议作为 `loom-desktop` 下的装配层或独立 `loom-runtime` 模块）与 `RuntimeModule` 注册方式（启动参数/初始化回调）。
