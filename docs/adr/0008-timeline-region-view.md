# ADR-0008: Timeline Region as an Event-Driven Temporal View

Status: Accepted（2026-12-15；用户要求“把时间轴处理好”，在 ADR-0007 的三维区域层之上细化）

日期：2026-12-15
关联决策：`docs/adr/0007-spatial-region-rendering.md`、`docs/adr/0002-spatial-source-model.md`
关联需求：`docs/08-TEMPORAL-AND-COMPOSITION.md`（时间维度与时间轴）、`docs/04-DESKTOP-AND-GRAPHICS.md`

## 1. 背景

- ADR-0007 已为底部 timeline 区域建立 GLX 三维面板，但其内容是固定的装饰性柱状动画，
  不读取任何真实事件数据，也不支持需求文档要求的缩放、回放、Live/History 区分和事件详情。
- 项目已有统一事件信封（`loom/platform/event.h`）与 SQLite 事件存储
  （`loom/platform/event_store.h`，docs/12），`SessionBootstrap` 已经持有 EventStore；
  时间轴视图应直接消费该数据源，而不是另建一套演示数据。
- 桌面 UI 线程不得做阻塞扫描（docs/04 §7）；事件加载必须低频、限量、可中断。

## 2. 决策

1. **数据源**：`LoomDesktop` 通过 `set_event_store()` 接收 bootstrap 持有的
   `loom::platform::EventStore` 指针；桌面不拥有存储、不打开第二份数据库。
   无事件源（如独立测试）时时间轴保持占位场景并明确提示，不伪造事件。
2. **映射**：事件按 `occurred_at_ms` 升序排列；x 轴为时间（窗口左/右边界），
   z 轴按 `source_id` 哈希分为三条轨道，柱高由 `severity` 与事件类型决定，
   颜色区分 Live（近期）、History（更早）与 Error/Critical（红）。
3. **状态模型**：时间窗口 `window_ms` 与中心 `center_ms` 维护当前视图；
   实时模式跟随最新事件，回放模式以“过去 → 计划”的方向推进游标，
   游标之后的事件视为计划（Planned），之前视为历史（History）。
4. **交互**（仅在 timeline 面板窗口内）：
   - 鼠标滚轮：缩放时间窗口（限幅 5 秒 ~ 24 小时）。
   - 左键拖拽：平移时间中心。
   - 左键单击：拾取最近事件，HUD 显示事件摘要（类型、来源、严重度、时间）。
   - `R`/`H`：切换回放 / 实时模式；`+`/`-`：缩放。
5. **刷新节奏**：UI 线程每 500ms 最多重建一次场景（上限 256 个事件）；
   回放时游标推进按帧累计，每 200ms 触发一次重建以避免抖动。
6. **只读历史**：时间轴仅查看与导航，不提供编辑/覆盖历史的操作；
   “从历史继续工作创建分支”属于对象/版本域，本 ADR 只保证不覆盖事件顺序。

## 3. 接口设计

```text
// loom-desktop
class LoomDesktop {
  void set_event_store(loom::platform::EventStore* store);
};

// loom-graphics3d
class Scene {
  void clear();  // 清空节点与连接（数据驱动视图重建）
};

class SpatialRenderer {
  bool pick_node_in(const Camera&, const Scene&,
                    float ndc_x, float ndc_y, std::string& picked_id);
};
```

## 4. 实施方案

1. `Scene::clear()` 清空 nodes/connections/selected，供时间轴重建。
2. `SpatialRenderer::pick_node_in()` 使用外部传入的 Camera/Scene 做纯数学投影拾取，
   不依赖渲染器内部 scene_，也不改变 GL 状态。
3. `LoomDesktop` 新增 `TimelineViewState`（窗口、中心、回放游标、选中事件、拖拽状态）
   与 `refresh_timeline_panel()` / `handle_spatial_event()`；
   面板窗口追加 `ButtonPress/Release/Motion/KeyPress` 事件掩码。
4. `render_spatial_panels()` 内按 500ms 节流调用刷新；回放推进按 200ms 重建。
5. HUD 纹理由 Cairo/Pango 生成单行文本（复用既有文字栅格化路径），
   选中事件时替换为事件摘要。

## 5. 测试与验收

- 无显示构建与 `ctest` 全量通过（时间轴无事件源时不得崩溃）。
- 真实 X11：确认 timeline 面板显示真实 `loom-events.db` 中的事件（含 bootstrap 写入的
  `loom.desktop.started`），滚轮/拖拽/单击/按键生效，截图归档。
- 边界：无事件、单事件、跨多轨道事件、窗口缩放限幅。

## 6. 非目标

- 不实现快照比较视图、按对象过滤、Sandbox 状态标记的完整语义（仍是 docs/08 的后续项）。
- 不把时间轴做成可编辑时间线，不在此改变任务/调度逻辑。
- 不引入第二套事件存储或网络同步。

## 7. 风险与缓解

- 事件增长：加载上限 256 条 + 500ms 节流，避免 UI 线程阻塞；
  后续可换增量查询。
- 交互冲突：仅在 timeline 面板窗口内处理指针/按键，其他面板行为不变。
- 时间锚点：无事件时使用当前视图占位，不用假数据填充。
