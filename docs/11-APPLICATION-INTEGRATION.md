# 11 --- Application Integration

## 1. 原则

外部应用继续作为独立软件运行。Loom
管理其启动、嵌入、焦点、状态和可用能力，不重写其专业功能。

## 2. Adapter 能力层级

按可靠性和维护成本评估： 1. 应用原生 API。 2. 官方插件/扩展。 3. CLI。
4. IPC / D-Bus / socket 等协议。 5. GUI 自动化。 6. Native
Bridge（最后手段）。

能力发现不代表可靠性已验证。每个能力应标注来源、版本范围、测试状态和风险。

## 3. 统一适配器接口

建议暴露： - `describe_application()` - `detect_capabilities()` -
`launch()` - `connect()` - `execute(operation)` - `query_state()` -
`cancel(operation_id)` - `collect_result()` - `disconnect()`

操作必须有超时、错误分类、权限检查和审计。

## 4. 远程应用

预留 Remote Adapter，用于远程 Windows/Linux
程序、文件传输和远程执行。第一版只定义接口和安全边界，不实现完整远程桌面系统。

## 5. 兼容性

应用升级可能改变窗口行为和 API。Adapter
必须声明支持版本，并提供健康检查和降级方式。
