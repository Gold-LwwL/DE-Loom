# 06 --- Interaction and Command Model

## 1. 统一 Operation Engine

命令、快捷键、鼠标、面板、拖放和 AI 提议最终都转换为统一
Operation。业务逻辑只实现一次。

Operation 建议字段：
`operation_id, type, target_ids, parameters, origin, context_id, requested_by, permission_scope, idempotency_key`。

执行结果包含状态、输出、错误、事件和可撤销信息（若支持）。

## 2. 对象化命令

命令面向对象和动作，不是 Shell 的替代品。示例：

``` text
open task t1 top
search "*.sh" to box Network
load model.gguf to box AI
show task t1
edit object iptables
run workflow network_check
```

属性表达示例：

``` text
archive[7z]
```

语法需支持对象名/ID、属性、路径、引号、空格、转义、正则、管道、补全、帮助、历史、多选和批量操作。

命令解析与执行分离：Parser 生成 AST/Operation；Operation Engine
做权限和上下文检查后调用领域接口。

## 3. 上下文和快捷键

快捷键按当前应用、视图、对象类型和用户 profile 解析。F1-F12 不应被 Loom
全局固定占用。提供冲突检测和可视化查询。

## 4. 输入方式

-   键盘优先。
-   鼠标和拖放必须可用。
-   命令面板是入口之一，不是唯一入口。
-   支持中文输入、组合输入、候选窗定位和焦点切换。
-   第一阶段集成 Fcitx5；兼容 IBus 的架构可预留，不重写拼音引擎。
-   剪贴板和拖放需遵循 X11 选择协议和目标应用行为。

## 5. 用户交互统一入口

命令、快捷键和桌面请求最终进入统一 Operation Engine。Brain 只把用户请求
转换为任务提案，不直接执行命令。

## 6. P10 任务分发

用户请求经 Brain 分类后进入不同 execution type：

| 请求 | execution type | Worker |
|---|---|---|
| 打开终端/浏览器/编辑器 | `application_action` | ApplicationActionWorker |
| 检查磁盘/内存/系统 | `command_execution` | CommandWorker |
| 打开/读取文档 | `document_operation` | DocumentWorker |
| 查找/定位对象 | `object_lookup` | ObjectLookupWorker |

`CommandWorker` 只执行白名单命令，禁止 shell 元字符和路径穿越。
`DocumentWorker` 当前支持读取，保存/编辑会明确返回 unsupported。

Brain 管理全局问题、确认和通知；Interaction 层负责具体 UI 呈现。Brain
不直接依赖某个面板控件。用户可从桌面通知、时间轴、命令面板或任务详情回答同一个持久化问题。
