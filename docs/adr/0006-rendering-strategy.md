# ADR-006: Rendering Strategy（继续 Cairo 路线，暂不引入 GLX/EGL）

Status: Proposed（2026-12-01；采纳推荐决策，当前不引入 GLX/EGL，GPU 按触发条件迁移）

日期：2026-12-01
关联审查：`docs/review/ARCHITECTURE-AUDIT.md`（X11 图形技术路线：当前为 2D Cairo 路径已验证，GLX/EGL 未验证）

## 1. 背景

当前桌面渲染采用 Cairo/Xlib 2D 路径（`docs/04-DESKTOP-AND-GRAPHICS.md` 评估过 GLX/EGL），
已通过 `loom-render`/`test_graphics` 验证区域绘制、Unicode 文字、SVG 图标、帧统计等基础能力。
`docs/04` 要求评估 GLX/EGL、VSync/Present/Composite、多屏同步与 GPU 资源生命周期，
但高优先级风险（复杂应用、驱动同步、GPU 渲染）尚未在本机完整验证（`NOT VERIFIED`）。
本阶段明确渲染策略：继续 Cairo 路线，当前不引入 GLX/EGL，并定义未来引入 GPU 加速的触发条件。

## 2. 决策

1. **当前继续使用 Cairo 路线**：桌面主渲染继续采用 Cairo/Xlib 2D 路径；不引入 GLX/EGL 渲染路径。
2. **不影响外部应用自身 GPU 渲染**：Loom 不管理外部应用自身的 GPU 渲染上下文与交换链；
   外部应用保持原样渲染（遵循产品原则：不重写外部应用、外部应用保持原样）。
3. **未来引入 GPU 加速的触发条件**（满足任一，且经过验证后，方可启动 GPU 渲染迁移）：
   - 性能阈值：在目标 GPU（NVIDIA/Intel，必要时 AMD 兼容）上，经测量出现可量化劣化
     （如高负载下帧时间/撕裂显著劣于 Cairo 基线），且明确故障模式。
   - 路径验证：GLX/EGL + Composite/Present/VSync 组合在目标驱动与多屏场景通过实测验证。
   - 架构决策：有明确的用户/架构决策要求 GPU 加速（用户指定硬件目标或功能需求）。
   - 功能需求：出现对 GPU 渲染有明确需求的场景（如复杂图形负载），且 Cairo 路径无法满足。
4. **升级路径预留（当前不变）**：渲染层保持后端可替换（接口化），为未来 GPU 迁移保留通道，
   但不引入当前 GLX/EGL 代码。

## 3. 接口设计（新增/扩展，仅接口层）

``` text
// 渲染后端接口（预留 GPU 迁移通道）
class RenderBackend {
  bool init(display, regions, backend_specific_config);
  bool render_frame() -> bool;                 // 与现有 renderer.render_frame() 语义一致
  void destroy();
  const std::string& backend_name() const;     // 当前 "cairo-xlib"
};

// 当前实现：CairoXlibBackend（继承 RenderBackend，实现 2D 渲染）
class CairoXlibBackend : public RenderBackend { /* 现有渲染逻辑 */ };

// 未来 GPU 后端（触发条件满足后才实现）
// class GpuXlibBackend : public RenderBackend { /* GLX/EGL 实现 + Composite/Present/VSync */ };
```

后端选择：`ApplicationRuntime`/桌面装配层按当前 `cairo-xlib` 选择当前后端；GPU 后端在触发条件满足并经验证后接入。

## 4. 实施步骤（本阶段：策略与接口预留）

1. 在 `loom-graphics/renderer.h` 将渲染后端接口化（`RenderBackend` 接口、后端名称），现有 Cairo 实现注册为 `CairoXlibBackend`。
2. 在装配层（ADR-001 Application Runtime）增加后端选择逻辑：当前默认 Cairo，未来按触发条件切换后端。
3. 文档固化“当前不引入 GLX/EGL”与触发条件（本文件）。
4. 保留现有 VSync/帧同步监测与 Composite/DAMAGE/Present 扩展清单（不新增代码）。

## 5. 依赖关系

- 渲染策略扩展仅依赖 `loom-graphics`（Cairo/Pango/Xlib 现有依赖）；不引入 GLX/EGL 依赖。
- 后端接口化不改变现有渲染行为与外部应用渲染（不管理外部 GPU 上下文）。

## 6. 测试方案

- 现有测试保持：`test_graphics`（Cairo 区域渲染、帧统计、Unicode）通过。
- 新增接口测试：后端选择逻辑当前稳定选择 Cairo；后端接口具备扩展点（未来 GPU 后端可接入）。
- GPU 验证不在本阶段：按触发条件，未来在目标环境补 GLX/EGL 组合实测（`NOT VERIFIED` 项持续跟踪）。

## 7. 回滚方案

- 本阶段仅接口化渲染后端、固化策略，不引入 GLX/EGL 代码、不改变现有渲染行为：
  若策略不采纳，回滚即恢复渲染后端直接使用 Cairo 实现，移除接口化与选择逻辑改动。

## 8. 非目标

- 本阶段不实现 GLX/EGL 渲染、不实现 GPU 加速、不验证 GPU 驱动组合。
- 不改变外部应用自身的 GPU 渲染（保持外部应用原样）。

## 9. 风险与需要用户确认

- 风险：若未来过早触发 GPU 迁移，可能引入驱动兼容风险；需以“触发条件 + 实测验证”约束，不提前实现。
- 需用户确认：未来 GPU 加速的触发条件与后端选择策略（本文件第 3 节）是否采纳。
