# P6 --- Editor and Composition

## 目标

建立原生文件格式的多视图编辑和可复用工作流结构。

## 范围

-   Parser Adapter 接口。
-   第一种文本格式的解析和源映射。
-   Text / Structured 双视图。
-   外部修改检测和冲突提示。
-   安全写回。
-   Node / Port / Connection 类型系统。
-   工作流图的基础编辑。
-   Copy / Reference / Fork 语义。

## 验收

-   原生文件格式和语义保持。
-   外部 vi/emacs 修改后 Loom 能检测并重新解析。
-   解析失败不破坏原文件。
-   结构视图修改能正确映射回原生文本。
-   空间布局变化不会意外改变工作流逻辑。
