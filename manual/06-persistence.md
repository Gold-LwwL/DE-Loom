# 配置持久化

桌面会把用户设置写入 profile 文件，默认位置是 `~/.loom/profile.conf`，命令历史写入同目录的 `command_history`。

## 会保存的内容

- 主题：`theme=dark|neon|paper`
- 动画速度：`speed=off|slow|normal|fast`
- 扫描根目录：`scan_root=<路径>`
- 中央应用：`central_app=<名称>`
- 中央占满/留半：`central_span=full|half`
- 停靠位置：`dock=left|center|right`
- 字体大小：`font=<8-40>`
- 颜色覆盖：`color.<角色>=#rrggbb`
- 应用启动参数：`app_args.<应用>=<参数>`
- 应用环境变量：`app_env.<应用>=KEY=VALUE`
- 区域尺寸：`board.<区域>=<像素>`
- 启动盒：`box.<名称>.command`、`box.<名称>.env`、`box.<名称>.arg`

## 保存时机

以下操作会自动保存 profile：

- 切换主题、速度、字体、颜色
- 调整 `layout` / `board` / `central` / `dock`
- 设置 `app ... args` 或 `app ... env`
- 创建或修改启动盒
- 启动或关闭嵌入应用
- 执行命令（命令历史）

## 恢复

下次启动桌面时，profile 会在创建布局之前加载：

- 主题、速度、字体、颜色立即生效。
- 区域尺寸在布局创建后应用。
- 中央应用会按 `central_app` 恢复。
- 启动盒和应用参数、环境变量会重新注册。

## 手动保存

`reload` 会重载对象、任务与时间轴，但不会重置 profile。需要强制落盘时，可以再次执行任意会保存 profile 的命令，例如 `status` 之后的 `font 14`。
