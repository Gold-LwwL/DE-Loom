# 应用嵌入

中央区域可以嵌入 X11 应用。应用窗口会被重新挂载到中央区域，并随布局变化调整大小。

## 启动应用

```text
app[xterm]
app[vim]
app[emacs]
app[gimp]
```

内置应用包括 `xterm`、`terminal`、`vim`、`nano`、`htop`、`top`、`bash`、`sh`、`emacs`、`gimp`、`firefox`。

## 括号属性

`app[<名称>]` 是命令接口的统一写法，方括号内是应用名，后面可以跟参数或子命令：

```text
app[vim] -v file.c
app[emacs] env
app[emacs] env KEY=VALUE
app[vim] args -R
app[emacs] show
app[emacs] close
```

- `app[<名称>] <参数...>`：启动应用，参数只对本次启动生效。
- `app[<名称>] env`：列出该应用生效的环境变量，包括应用级、盒子级和继承级。
- `app[<名称>] env KEY=VALUE`：设置该应用持久化的环境变量。
- `app[<名称>] args [参数...]`：查看或设置该应用持久化的启动参数。
- `app[<名称>] args clear`：恢复默认启动参数。
- `app[<名称>] show`：显示当前启动参数和环境变量。
- `app[<名称>] close`：关闭当前嵌入应用。

## GUI 应用

`vim` 和 `emacs` 默认直接启动图形版本，不经过 `xterm`。这样可以直接在 GUI 中输入 `:q`、使用菜单和快捷键。

```text
app[vim] -v /tmp/demo.c
app[emacs]
```

## 关闭应用

```text
app close
close
F8
```

## 启动盒

启动盒把环境变量、启动命令和启动参数打包，方便一键启动：

```text
box dev create
box dev env EDITOR=vim
box dev cmd emacs
box dev arg -nw
box dev run
box dev show
box dev del
```

- `create`：创建盒子。
- `env KEY=VALUE`：设置盒子环境变量。
- `cmd <程序> [参数...]`：设置启动命令和初始参数。
- `arg <参数...>`：追加启动参数。
- `run`：按盒子启动应用。
- `show`：显示盒子配置。
- `del`：删除盒子。

盒子配置会写入 profile，重启桌面后仍然可用。
