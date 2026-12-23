# ADR-0007: Desktop Spatial Region Rendering（五区域 GLX 三维视觉层）

Status: Accepted（2026-12-15；用户明确要求桌面区域具备三维视觉效果，按 ADR-0006 触发条件第 4 条启动）

日期：2026-12-15
关联决策：`docs/adr/0006-rendering-strategy.md`（渲染策略与 GPU 迁移触发条件）
关联需求：`docs/04-DESKTOP-AND-GRAPHICS.md`、`docs/05-X11-APPLICATION-EMBEDDING.md`

## 1. 背景

- 当前真实 X11 会话已经验收：单一主窗口、五个布局区域（header / navigation /
  central / context / timeline）、中央区域真实 reparent 嵌入 xterm、resize 同步、
  键盘输入与关闭清理均可用（`docs/audit/PHASE1-DESKTOP-RESULT.md` 第 7 节）。
- 但五个区域内目前只有 Cairo/Pango 绘制的平面标题和边框，没有三维深度、透视或
  体积感；用户要求“区域内的内容实现三维的视觉效果”。
- `loom-graphics3d` 已存在 Camera、Scene、GLX Context 与 SpatialRenderer 基础，
  但它是独立顶层窗口原型，且渲染数学与资源生命周期存在缺陷：透视矩阵宽高比、
  LookAt 平移、viewport 更新、双缓冲交换、节点索引与动画表达均需修正后才能
  作为桌面区域渲染层使用。
- ADR-0006 的 GPU 迁移触发条件第 4 条为“出现对 GPU 渲染有明确需求的功能场景”，
  本次用户明确的三维视觉需求满足该触发条件；因此不是推翻 Cairo 基础设施，而是
  在既有 Cairo 文字/图标能力之上接入一个可回退的 GLX 三维区域层。

## 2. 决策

1. **在五区域主窗口内接入 GLX/OpenGL 三维视觉层**：每个区域容器内创建一个
   桌面拥有的 GLX 子窗口，直接使用主 DisplayConnection，不创建第二个 X 连接，
   不引入 EGL/Wayland，不要求合成器。
2. **保留真实外部应用嵌入**：中央区域的 xterm 仍通过 XReparentWindow 成为
   central 容器的子窗口并可交互；三维画布位于应用窗口之下并留出右侧/底部边缘，
   不允许用截图或贴图冒充嵌入。
3. **区域标识与三维内容共存**：区域名称由 Cairo/Pango 生成透明文字纹理，以
   OpenGL HUD 方式绘制在三维场景之上；不伪造三维字体排版，保留原生文字清晰度。
4. **可回退**：若 GLX 不可用或某个区域上下文创建失败，该区域保持现有 Cairo
   背景/标题渲染，桌面仍可运行；日志必须记录失败原因，不得静默伪装成功。
5. **复用并修正 `loom-graphics3d`**：统一维护 Camera/Scene/GLXContext；补齐
   viewport、投影、LookAt、双缓冲、深度/光照、节点立方体与连接线渲染；不新建
   第二套三维模型。
6. **线程与生命周期**：三维渲染只发生在桌面 UI/事件线程；区域子窗口随布局
   同步移动缩放；显示变化重建或容器销毁时先释放 GLX 面板，再销毁 X 窗口。

## 3. 接口设计

```text
// loom-graphics3d
class GLContext {
  bool init(DisplayConnection&, Window);
  bool make_current();
  bool swap_buffers();
  bool resize(int width, int height);
};

class SpatialRenderer {
  // 在既有 X 连接与父窗口下创建三维子窗口（桌面区域使用）。
  bool create_child(DisplayConnection&, Window parent,
                    int width, int height, const std::string& title);
  bool render_frame(Camera&, Scene&);
  void set_hud_texture(const uint8_t* rgba, int width, int height);
  void release();
};

class Camera {
  void set_aspect(float aspect);
  void orbit(double theta_x, double theta_y);
};

// loom-desktop
class LoomDesktop {
  void init_spatial_panels();
  void sync_spatial_panels();
  void destroy_spatial_panels();
};

// loom-x11：reparent 时允许指定宿主内目标几何，保证中央应用窗口按三维舞台布局放置。
class ReparentEngine {
  bool attach(Window host, Window client,
              int x = 0, int y = 0,
              unsigned int width = 0, unsigned int height = 0);
};
```

## 4. 实施方案

1. 修正 `camera.cc` 的透视矩阵、LookAt 与 orbit 视图计算；补充宽高比接口与
   单元测试断言。
2. 重写 `gl_context.cc` 的 visual 选择、上下文绑定、能力查询与释放路径：显式
   请求 RGBA/深度/双缓冲，保存 drawable，支持 `make_current/swap_buffers`，
   释放时先解绑上下文再销毁。
3. 扩展 `renderer.cc`：支持既有连接下的子窗口创建；每帧按实际窗口尺寸设置
   viewport；启用深度测试与光照；地面网格、坐标轴、节点立方体、连接线、
   选中高亮和文字纹理 HUD；按双缓冲能力交换/刷新。
4. 桌面装配：`LoomDesktop::init_spatial_panels()` 在 `init_graphics()` 中调用，
   为五个区域建立不同场景（状态带、导航对象图、中央工作空间、上下文星丛、
   时间轴轨道）；`sync_layout_children()` 中同步面板几何；`destroy_layout_containers()`
   中先释放面板。
5. 中央嵌入布局：`ReparentEngine::attach` 增加可选宿主内 x/y/w/h；
   `sync_embedded_applications()` 计算带标题条和三维边缘的应用矩形，嵌入窗口
   配置到该矩形并保持在三维画布之上；区域调整/折叠后同步应用窗口。
6. 帧循环：空闲时先渲染 Cairo 底图，再更新动画并渲染五个 GLX 面板；任一面板
   失败不影响事件循环。

## 5. 依赖关系

- `loom-desktop-core` 新增依赖 `loom-graphics3d`；后者复用 `loom-x11`、X11、
  OpenGL/GLX 与现有线程库，无新增外部依赖。
- 文字纹理由 `loom-desktop-core` 已有的 Cairo/Pango 依赖生成，经通用 RGBA
  字节上传；`loom-graphics3d` 不反向依赖 Cairo/Pango。
- 不改变外部应用自身 GLX/EGL 渲染；Loom 只管理自己的子窗口与上下文。

## 6. 测试方案

- 单元测试：Camera 投影/视图符号与宽高比、Scene 节点/连接解析不变；
  `test_graphics3d` 保持纯 C++ 部分可无显示运行。
- 构建/回归：全量 CMake 构建与 `ctest`；桌面布局/X11/嵌入测试全部保留。
- 真实 X11 验收：`DISPLAY=:0` 启动后确认五个 GLX 子窗口存在、逐帧渲染无 GLX
  X error、五区域可见透视内容；截屏核对深度/光照/运动；调整主窗口大小后区域、
  面板与嵌入应用同步；退出清理 GLX 窗口与上下文。
- 回退验证：设置 `LOOM_SPATIAL=0` 或禁用 GLX 时，桌面仍能以 Cairo 路径运行。

## 7. 回滚方案

- 功能开关：`LOOM_SPATIAL=0` 可不重新编译关闭三维面板，回到 Cairo 区域渲染。
- 代码回滚：移除 `LoomDesktop` 的面板装配调用与 `loom-desktop-core` 对
  `loom-graphics3d` 的链接；恢复 `ReparentEngine::attach` 的全尺寸语义；
  `loom-graphics3d` 修正可独立保留，不影响 Cairo 主路径。

## 8. 非目标

- 不实现完整 Spatial 编辑/组合引擎（仍由 ADR-0002/0003 约束）。
- 不做基于外部 3D 引擎的场景图、骨骼动画或着色器渲染器；当前使用固定管线
  immediate mode 只为区域视觉与后续 SpatialView 打基础。
- 不把外部应用窗口截图贴进三维场景；嵌入仍为真实 X11 reparent。
- 不以三维动画替代文字可读性；区域标识继续使用真实字体栅格化纹理。

## 9. 风险与缓解

- 驱动/GLX 兼容风险：显式请求失败时逐级回退 visual，并最终回退 Cairo；
  不在主循环隐藏错误。
- 多上下文与 X error 风险：所有面板共享同一 DisplayConnection，仅 UI 线程操作；
  每帧 MakeCurrent 后 SwapBuffers，释放顺序为面板 -> 区域窗口 -> 主窗口。
- 性能风险：每帧仅 5 个轻量 immediate-mode 场景；监控线程仍不与渲染共享布局状态。
- 视觉遮挡风险：中央应用窗口明确留边并保持在面板之上；其余区域 HUD 位于
  场景上方，避免文字被遮挡。

## 10. 暂停（2026-12-23）

中央区域的 GLX 子窗口先从堆叠中退出。中央 host 只保留被嵌入的客户窗口和
必要的空背景；左右、顶、底暂时退回 Cairo 渲染。`loom-graphics3d` 模块和
`LOOM_SPATIAL=0` 回退开关继续保留，不删除三维代码。

这里需要区分两件事：

1. ADR-0002 的 Spatial 是和 Text/Structured 共享源模型的视图。
2. 当前面板上的 GLX 方块只是区域视觉层，不是这个 Spatial 视图。

在 Emacs 菜单和一个 GTK 对话框通过真实嵌入验证之前，不把新的空间文档视图
接回中央容器，也不实现新的空间文档视图。
