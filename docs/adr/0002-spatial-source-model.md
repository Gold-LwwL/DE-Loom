# ADR-002: Spatial View（Text/Structured/Spatial 共享源模型）

Status: Proposed（2026-12-01；采纳推荐决策，本阶段仅建骨架，完整 Spatial 后续实现）

日期：2026-12-01
关联审查：`docs/review/ARCHITECTURE-AUDIT.md`（A-2：Spatial 视图与组合引擎未实现，违反产品原则第 6 条）

## 1. 背景

`docs/10-EDITOR-AND-NATIVE-FORMATS.md` 要求 Text View、Structured View、Spatial View
共享同一个可追溯源模型，且视图不能各自维护互相冲突的副本；
但当前实现仅有 Text/Structured 视图（`document_model`），Spatial 视图无任何实现（审查问题 A-2）。
本阶段不实现完整 Spatial 功能，先建立可支撑三类视图与后续编辑/组合的架构边界。

## 2. 决策

建立统一的 **Source Model（源模型）+ Source Mapping（源映射）** 架构，作为三类视图与编辑器编辑/写回的基础：

1. **Source Model（共享源模型）**：定义单一的规范文档结构模型（`DocumentSourceModel`），
   承载内容节点、结构化字段、代码/规则源位置、图像/标注锚点等；模型带可追溯元数据
   （内容哈希、模型版本、生成/编辑血缘、来源对象引用），保证 Text/Structured/Spatial 共享同一模型、无冲突副本。
2. **Source Mapping（源映射）**：建立源模型 → 原生格式（如 Markdown）与 → Spatial 节点/区域的映射：
   - `parser`（Parser Adapter）输出：规范源模型 + 诊断 + 源位置；
   - `writer`（安全写回）消费规范源模型，产出对原生格式的**最小必要编辑**；
   - Spatial 视图消费规范源模型渲染节点/关系/标注。
3. **职责划分**：
   - **Parser**：识别类型/编码、解析原生语法、保留注释/顺序/源位置、产生诊断，输出源模型；失败保留原文。
   - **View**：只渲染源模型（Text/Structured/Spatial），不拥有独立副本。
   - **Edit Operation**：对规范源模型做可追溯修改（带操作 ID、幂等键、血缘），不直接改原生文件。
   - **Writer**：将编辑后的源模型应用为最小必要原生编辑，做冲突检测、权限与安全写回（原子、失败保留原文件），不污染原生文件语义。
4. **外部文件变化检测**：复用现有 `ConflictCheck`（mtime + hash 双重检测）作为共享机制，
   在读取源模型与写回前检测外部变更，冲突时提示合并，不静默覆盖。
5. **原生格式保持**：本阶段不迁移任何用户文件；只建立解析/写回/映射能力与共享模型，用户文件格式语义不变。
6. **范围边界**：本阶段只建立源模型/映射/职责接口与集成（外部变更检测、编辑器测试骨架）；
   完整 Spatial 视图渲染、Spatial 编辑功能不实现。

## 3. 接口设计（新增）

``` text
// 源模型（规范、可追溯）
struct SourceModel {
  std::string version;            // 模型版本
  std::string content_hash;       // 内容哈希（编辑/写回一致性）
  std::vector<ContentNode> nodes; // 内容节点（含结构化字段/源位置/锚点）
  std::string lineage;            // 血缘/来源引用
};

// 源位置（源映射：规范模型 -> 原生文本位置）
struct SourceMapping {
  std::string native_format;
  std::vector<SourceLocation> positions; // 原文行/列/偏移映射
};

struct ParserAdapter {
  ParseResult parse(const std::string& native_text);  // -> SourceModel + diagnostics + SourceMapping
  ParseResult parse(const std::string& native_text, SourceMapping* out_mapping);
};

struct EditOperation {
  std::string op_id; std::string idempotency_key; SourceModel effect;   // 对源模型的编辑结果
  SourceMapping effect_mapping;                                          // 编辑对应的原生编辑映射
};

struct Writer {
  bool write_minimal_edit(const SourceModel& model, const SourceMapping& mapping); // 最小原生编辑，安全写回
};
```

Spatial 视图（Spatial）渲染接口预留：
`SpatialView::render(SourceModel& model) const -> RenderResult`，本阶段仅定义接口，不实现渲染。

## 4. 实施步骤（本阶段：架构与骨架）

1. 在 `loom-editor` 定义/扩展源模型与映射接口（`parser_adapter.h` 扩展、新增源模型接口）。
2. 定义 `ParserAdapter` 输出（规范模型 + 源位置 + 诊断），现有 Markdown Parser Adapter 先扩展输出源位置/可追溯模型（保持原生语义）。
3. 实现 `EditOperation`（对源模型的可追溯编辑，带幂等键与血缘）与 `Writer`（消费模型、产出最小原生编辑、冲突检测 + 安全写回）。
4. 将现有 `ConflictCheck`（mtime + hash）接入“读取源模型 → 检测外部变更 → 冲突提示合并”流程。
5. 定义 `SpatialView` 渲染接口与占位实现（仅渲染骨架或明确为空接口 + 后续实现计划）。
6. 为“解析失败保留原文”“写回失败保留原文件”“三种视图共享同一模型”提供测试骨架。

## 5. 依赖关系

- 源模型/映射/编辑/写回均在 `loom-editor` 内；`loom-editor` 依赖现有 `loom-object`、`loom-platform`（不变）。
- SpatialView 渲染接口不引入新外部依赖；跨模块仅通过源模型接口通信。
- 不改变原生文件格式（源模型是内部规范模型，不作为用户文件权威格式）。

## 6. 测试方案

- 单元测试：Parser 输出源模型与源位置正确、解析失败保留原文；EditOperation 可追溯、幂等；Writer 最小编辑正确、写回失败保留原文件。
- 集成测试：外部文件 mtime/hash 变化触发冲突检测并提示合并，不静默覆盖。
- 共享模型验证：Text/Structured 视图与规范源模型一致（同一模型渲染，无冲突副本）。
- 验收条件：本阶段建立可运行源模型/映射/编辑/写回骨架，Spatial 渲染接口存在且可扩展；产品原则第 6 条有架构实现证据。

## 7. 回滚方案

- 本阶段新增内部源模型/映射接口，不迁移用户文件、不改原生写回行为（写回保持现有安全写回语义）；
  若方案不采纳，回滚即移除源模型/映射/EditOperation/Writer 接口与新增骨架，恢复现有 Markdown 编辑路径。

## 8. 非目标

- 本阶段不实现完整 Spatial 视图渲染与 Spatial 编辑功能。
- 不要求迁移任何用户文件的格式。
- 不改变原生文件格式与语义原则。

## 9. 风险与需要用户确认

- 风险：源模型设计若过度复杂，可能阻碍现有编辑；需在接口设计上保持“规范模型 + 最小原生编辑”，不引入私有格式迁移。
- 需用户确认：源模型的具体结构范围（节点/锚点/字段）与 SpatialView 是否按“渲染接口预留、本期不实现”执行。
