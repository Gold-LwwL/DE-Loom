# ADR-003: Composition Engine（最小组合操作集）

Status: Proposed（2026-12-01；采纳推荐决策，Merge 冲突默认“待确认不自动合并”）

日期：2026-12-01
关联审查：`docs/review/ARCHITECTURE-AUDIT.md`（A-2：组合引擎仅实现校验与 copy/reference，范围与语义未定义）

## 1. 背景

`docs/08-TEMPORAL-AND-COMPOSITION.md` 定义节点/端口/连接类型系统、Weave/Braid/Prune/Graft/
Split/Merge/Fork/Branch/Collapse/Assemble 等组合操作；但当前实现仅 `workflow_graph.cc`（校验）与
`workflow_ops.cc`（copy/reference），高级组合操作未实现，范围与语义不明确（审查问题 A-2）。
本阶段只定义**最小组合操作集**的语义与边界，不提前实现没有明确语义的高级操作。

## 2. 决策

定义最小组合操作集（Branch、Merge、Copy、Reference），明确节点身份与关系、版本与冲突、
操作可逆性；未定义语义的高级操作（Weave/Braid/Prune/Graft 等）不进入实现。

### 2.1 操作语义
- **Copy**：复制节点得到新节点；新节点获得独立身份（派生节点 ID），原节点不变；记录复制血缘与来源节点。
- **Reference**：创建引用别名，指向已有节点；不复制节点内容，写回时仍引用原节点（依赖节点稳定 ID）。
- **Branch**：将一条路径/子图分裂为独立分支，生成新的血缘分支标识；原路径与分支各自独立演进，互不覆盖。
- **Merge**：合并两个分支的对应节点/关系；合并时按冲突策略处理（见冲突处理），产生合并结果与冲突记录。

### 2.2 节点身份与关系
- **节点身份**：每个节点有稳定 `node_id`（派生、不可变），并带版本 `node_version`（复制/分裂生成新版本，原版本不可变）。
- **关系**：节点/边有类型与方向（source/target 类型、有向关系），类型不匹配明确报错；关系带版本引用。
- 节点/端口/连接的类型系统维持现有 `workflow_graph`（Node/Port/Connection），不新增类型依赖。

### 2.3 版本与冲突处理
- 版本：节点与关系带版本；修改通过版本演进，不直接改写历史节点。
- 冲突：Merge/分支操作产生冲突记录（冲突节点、双方版本、差异）；冲突时产生“待用户确认”的记录，
  不静默合并、不静默丢弃。冲突处理策略由用户/规则确定，本阶段只定义“产生冲突记录并等待确认”的语义。

### 2.4 操作可逆性
- 每个组合操作必须可证明可逆：操作记录操作 ID、输入版本、输出版本与逆操作，
  通过操作历史（与 Editor 现有 history 机制一致）支持撤销/回退；不可逆操作（如物理删除）不作为组合操作提供。

### 2.5 范围边界
- 本阶段只实现上述最小操作集接口与最小实现（Branch 可先用分裂语义、Merge 先实现冲突检测与待确认流程）；
  Weave/Braid/Prune/Graft/Split/Merge 的高级语义、Collapse/Assemble/Fork 等不在本期实现。

## 3. 接口设计（新增/扩展）

``` text
// 扩展 workflow_graph：节点带版本，关系带类型与版本引用
struct GraphNode {
  std::string node_id;        // 稳定派生 ID
  int64_t node_version;       // 版本（复制/分裂产生新版本）
  std::string type;           // 节点类型
};

struct GraphEdge {
  std::string source_node;
  std::string target_node;
  std::string type;           // 关系类型
  int64_t version_ref;        // 关系版本引用
};

struct GraphOperation {           // 组合操作（可追溯、可逆）
  std::string op_id;
  std::string idempotency_key;
  std::vector<GraphNode> input_nodes;
  std::vector<GraphEdge> input_edges;
  GraphOperation result;        // 操作结果（含版本、分支标识）
  GraphOperation inverse;       // 逆操作（支持撤销）
  std::string conflict_reference; // 冲突记录引用（Merge 等）
};

class CompositionEngine {
  bool branch(GraphOperation& op);   // 分裂生成分支
  bool merge(GraphOperation& op, const std::string& conflict_policy); // 合并（含冲突记录）
  bool copy_node(const std::string& node_id, std::string* new_node_id);
  bool reference_node(const std::string& target_node_id, std::string* alias_id);
  bool undo(const std::string& op_id);        // 基于逆操作回退
};
```

节点身份与关系、版本与冲突处理均复用现有 `WorkflowGraph` 类型，新增 `GraphOperation` 记录机制，
与 Editor 现有 history/idempotency 机制一致（统一经 `loom-platform::EventBus` 记录操作事件）。

## 4. 实施步骤

1. 扩展 `workflow_graph`：节点/边增加 `version`、`type`、版本引用（结构层，不引入新依赖）。
2. 实现 `GraphOperation` 记录（操作 ID、幂等键、输入/输出版本、逆操作、冲突引用）与操作历史机制。
3. 实现最小操作：`copy_node`/`reference_node`（现有扩展）、`branch`（分裂语义）、`merge`（冲突检测 + 待确认记录）。
4. 实现 `undo(op_id)` 逆操作回退（基于逆操作记录）。
5. 组合操作通过 EventBus 记录可追溯事件（类型、op_id、节点版本、冲突引用）。
6. 为最小操作集提供测试骨架（类型不匹配报错、幂等、可逆、Merge 冲突记录）。

## 5. 依赖关系

- 组合引擎依赖：`loom-editor`（`workflow_graph`）+ `loom-platform`（EventBus/history/事件持久化）；无新外部依赖。
- 不依赖 Object/Task/Scheduler（组合为编辑器内部结构操作）；不反向依赖编辑器。
- 新增类型仅限结构内部（GraphOperation），保持与现有架构边界一致。

## 6. 测试方案

- 单元测试：类型不匹配报错；copy/reference 身份与血缘正确；branch 分支独立演进不覆盖原路径；merge 冲突记录与待确认；操作幂等；undo 可逆。
- 集成测试：组合操作可追溯（事件含 op_id、版本、冲突引用），写回不破坏原生语义（组合为内部模型，不直接改文件）。
- 验收条件：最小组合操作集（Branch/Merge/Copy/Reference）可运行、可验证可逆与冲突处理，满足“有明确语义的扩展可指导实现”；高级组合操作明确不在本期范围。

## 7. 回滚方案

- 组合操作是编辑器内部结构能力，现有 `workflow_graph` 校验与 copy/reference 保持不变：若本方案不采纳，
  回滚即移除 GraphOperation/CompositionEngine 扩展与新增操作实现，恢复现有工作流校验与 copy/reference。

## 8. 非目标

- 不实现 Weave/Braid/Prune/Graft/Collapse/Assemble/Fork 等未定义语义的高级组合操作。
- 不把组合操作直接作用于原生文件（保持原生格式原则，组合为内部工作流结构）。

## 9. 风险与需要用户确认

- 风险：Merge 冲突策略若定义过宽，可能产生大量待确认事项；需在用户确认冲突处理策略（是否自动采用保守策略、还是完全等待用户确认）。
- 需用户确认：合并冲突的默认处理策略（建议：默认产生冲突记录并等待用户确认，不自动合并）。
