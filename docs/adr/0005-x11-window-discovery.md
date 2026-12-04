# ADR-005: X11 Window Discovery（兼容 WM 与无 WM 的窗口发现机制）

Status: Proposed（2026-12-01；采纳推荐决策，有 WM 候选选择按类名/pid 优先）

日期：2026-12-01
关联审查：`docs/review/ARCHITECTURE-AUDIT.md`（X11 技术路线风险：WindowDiscoverer 仅枚举 root 直接子窗口，有 WM 时无法发现 frame 下应用）

## 1. 背景

当前 `WindowDiscoverer`（`src/loom-x11/src/embedding.cc`）仅枚举 root 直接子窗口，并读取
`_NET_WM_NAME`/`WM_NAME`/`_NET_WM_CLASS`/`WM_CLASS`/`_NET_WM_PID` 等属性识别应用。
在有 WM 的会话中，应用窗口位于 WM frame 之下，直接枚举 root 子窗口无法可靠发现；
`docs/05-X11-APPLICATION-EMBEDDING.md` 要求兼容有 WM 与无 WM，并考虑 EWMH、`_NET_CLIENT_LIST`、WM Frame。
本阶段定义兼容两种会话的发现机制与嵌入/发现/生命周期边界。

## 2. 决策

建立分层、可降级的 X11 窗口发现机制，统一处理有 WM 与无 WM 环境；
**发现负责“识别候选窗口与候选归属”，嵌入与生命周期管理仍由 `ReparentEngine`/`EmbeddingPolicy` 负责**。

1. **无 WM 发现（基线，保留）**：枚举 root 直接子窗口，读取属性识别应用（现有 `WindowDiscoverer::discover()` 作为基线，在确认无 WM 或 WM 不参与包装时使用）。
2. **有 WM 发现（新增）**：
   - 先检测 WM 会话：通过 X11 核心 `XGetWMInfo` 检测 WM 存在，或检查 EWMH 原子
     （如 `_NET_FRAME_ROOT`、`_NET_CLIENT_LIST`）是否存在；
   - 有 WM 时优先使用 EWMH 获取 frame 窗口（`_NET_FRAME_ROOT`/frame 类名/WM frame），
     不足时使用 `_NET_CLIENT_LIST`（`_NET_CLIENT_LIST_WINDOWS` + `_NET_WM_PID`）获取顶层客户端；
   - 对候选窗口通过其自身 `XQueryTree` 解析真实父窗口，排除 override-redirect 窗口；
   - 解析归属：应用 id/类名/pid（与现有属性读取一致）。
3. **优先级与选择策略**：多候选时按“类名/pid 匹配应用标识 > 视图状态 > 优先级”选择候选，
   发现只返回候选，不自动决定嵌入（嵌入决策保持由桌面/用户策略决定）。
4. **边界明确**：
   - 发现边界：识别候选窗口、候选归属、有效性校验（窗口存在、属性可读），输出 `WindowInfo`；
   - 嵌入边界：`ReparentEngine::attach/detach/resize/focus/minimize/handle_destroy` 仍负责重父化、映射、焦点、生命周期与销毁；
   - 生命周期边界：发现的窗口 ID 调用前校验有效性，窗口失效（unmap）时调用后校验，失败不静默。
5. **降级**：无 WM、EWMH、`_NET_CLIENT_LIST` 任一不可用时，回退到无 WM 直接枚举基线，
   保证至少在简单会话下可发现；任何发现失败都不静默返回。

## 3. 接口设计（新增/扩展）

``` text
// 扩展 WindowInfo：保持现有结构，新增候选归属标识（可选，由发现提供）
// 新增发现接口（WindowDiscoverer 扩展，不改变 ReparentEngine 接口）
enum class DiscoveryMode { NoWm, WithWmEhM, WithWmClientList, FallbackNoWm };

DiscoveryMode discover_mode(Display* dpy);   // 检测 WM/EWMH/客户端列表可用性
std::vector<WindowInfo> discover(DiscoveryMode mode);  // 返回候选窗口（含候选归属）
struct WindowInfo {
  Window window;
  bool is_viewable; std::string app_id; std::string app_class; pid_t pid;
};

// 归属解析（有 WM 时）
struct FrameDiscovery {
  bool found; Window app_window; std::string app_id; std::string frame_ref;
};
FrameDiscovery discover_application(Display* dpy, const std::string& app_identifier);
```

发现逻辑实现为可独立测试的核心（WM/EWMH/客户端列表属性解析、真实父窗口解析、候选过滤），
不修改 `ReparentEngine` 现有接口（嵌入行为不变）。

## 4. 实施步骤

1. 在 `loom-x11` 扩展 `WindowDiscoverer`：新增 `discover_mode()`（检测 EWMH/WM/客户端列表可用性）、`discover()`（按模式执行无 WM/有 WM 发现）、`discover_application()`（候选归属解析）。
2. 实现有 WM 发现：EWMH frame 获取、`_NET_CLIENT_LIST` 获取、真实父窗口解析、override-redirect 排除、属性读取复用现有逻辑。
3. 保持现有 `discover()`（无 WM 基线）与 `WindowDiscoverer` 的 RAII/错误不静默约束不变。
4. 扩展 `docs/05` 兼容性测试矩阵（有 WM 会话的嵌入/发现测试占位）。
5. 新增发现层测试（属性解析、模式降级、候选过滤——真实 X 环境测试，无 X 环境仅测试逻辑与降级路径）。

## 5. 依赖关系

- 发现层依赖：`loom-x11`（现有 X11 库），不依赖上层领域模块、不依赖运行时装配层（不新增循环）。
- EWMH 依赖：使用 Xlib 的 EWMH 属性/窗口查询（Xlib 已含基础扩展能力，必要时使用 Xlib 可用的 EWMH 访问），无需引入新图形依赖。

## 6. 测试方案

- 单元/逻辑测试：模式检测、属性解析（类名/pid/客户端列表）、候选过滤与降级（无 WM 基线、任一扩展不可用时回退）。
- 集成测试（真实 X 环境）：有 WM 会话下 `discover_application` 可识别应用窗口；发现失败不静默、窗口失效校验有效。
- 嵌入测试（真实 X 环境，与 ADR-001 装配结合）：有 WM 会话下重父化候选窗口成功。
- 验收条件：在无 WM 与有 WM（含 EWMH/客户端列表可用/不可用）环境下，发现机制均输出有效候选；嵌入与生命周期边界清晰，发现失败有明确错误而非静默。

## 7. 回滚方案

- 发现机制为 X11 模块的扩展：若方案不采纳，回滚即移除新增发现方法（`discover_mode/discover/discover_application`），
  恢复现有“root 直接枚举 + 属性识别”的发现基线；`ReparentEngine` 与嵌入行为不变。

## 8. 非目标

- 不重写外部应用、不改变嵌入后的窗口父子关系（嵌入仍由 `ReparentEngine` 负责）。
- 不引入 EWMH 特有扩展依赖（优先用 Xlib 可用能力）。
- 不实现完整多屏/热插拔（发现只负责窗口识别）。

## 9. 风险与需要用户确认

- 风险：有 WM 会话发现逻辑若复杂，可能误选候选；需以“候选 + 归属解析 + 策略选择”约束，不自动嵌入。
- 需用户确认：有 WM 发现的候选选择策略（默认按“类名/pid 匹配应用标识优先”，确认该优先级）。
