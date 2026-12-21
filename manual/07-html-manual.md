# HTML 手册

手册源文件是项目根目录 `manual/` 下的 Markdown 文件。桌面命令和 CLI 都可以把它生成静态 HTML 书。

## 生成

```text
manual build
manual build /tmp/loom-manual-html
```

CLI 形式：

```text
loom-manual-cli build manual build/manual-html
```

## 输出

```text
<输出目录>/index.html      目录页
<输出目录>/<章节>.html     每章一页
<输出目录>/manual.html     单页合订本
<输出目录>/style.css       样式表
```

## 样式

HTML 采用类似 LFS 手册的布局：

- 左侧固定目录，当前章节高亮。
- 正文单栏，适合长文阅读。
- 章节底部有上一章 / 下一章导航。
- 支持代码块、表格、引用、列表、链接和图片。
- 窄屏时目录折叠到顶部。

## Markdown 支持

当前支持：

- 标题（`#` 到 `######`）
- 段落
- 无序列表和有序列表
- 引用
- 围栏代码块
- 链接和图片
- 粗体、斜体、删除线、行内代码
- 分隔线

## 在桌面中阅读

```text
manual
manual 03
manual command
manual close
```

- `manual` 显示章节列表。
- `manual <编号|ID|标题片段>` 打开对应章节。
- `manual close` 或 `Esc` 关闭手册。
- `PageUp` / `PageDown` 翻页。
