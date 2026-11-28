# P3 --- Interaction and Brain Foundation

## 目标

建立统一交互入口和最小可用 Brain 监督循环。

## 范围

-   Operation Engine。
-   基础命令解析与上下文快捷键。
-   Fcitx5 集成。
-   Event Bus / Event Envelope。
-   Brain State Collector。
-   Decision Engine 的规则优先路径。
-   Model Gateway（本地模型 HTTP 接口）。
-   持久化用户问题和确认。
-   Patrol Engine 基础定时巡检。

## 验收

-   命令、快捷键和图形操作可调用同一 Operation。
-   Brain 可接收用户请求、创建任务提案、跟踪状态。
-   不确定问题可咨询本地模型。
-   无法确定时向用户创建问题。
-   用户答复后流程继续。
-   Brain 不直接执行具体业务命令。
-   Brain 重启后恢复待处理事项。
