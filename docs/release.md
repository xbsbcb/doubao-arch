# 通用安装验收

基线使用适配器 v1.5.1。公开源码采用独立 Git 历史，只发布可审查的源码、协议声明、校验清单、测试和文档。第三方程序、词典、模型、个人文件和原开发机历史都不发布。

- Arch x86_64 上使用 makepkg 标准流程。构建阶段只用已校验的源文件，系统包仅向 /usr 写入。安装不重启桌面，不修改个人快捷键或已有输入法配置。
- 全新用户无需语音和扩展词库即可用基础拼音。资源下载、校验、建立索引和启用均以登录用户操作。失败时保留已验证的语音模型和现有词库，不启动云端识别。
- GTK 设置页和命令行共用资源管理逻辑，提供 LiteASR、General、Context、Pro、流式预览，提供通用、技术、专业、生活词库和组合配置。已有个人短语、按键、外观和未变更的资源开关须保留。
- 检查真实安装树的拼音、合成语音、词库查询、Wayland 焦点和窗口位置，验证资源失败可重试。GitHub 与 AUR 分别核实发布状态。

## 2.0.0 验证记录

在独立的 Arch 用户目录、安装树和 niri 桌面执行。构建使用系统 Python、Clang、LLVM 和 Arch 的 libc++，没有依赖开发机的个人工具路径。

| 检查 | 结果 |
|---|---|
| 基础包 | 通过 makepkg 的运行依赖、构建依赖、三份 SHA-256 及 check()。无语音模型时，nihao 返回“你好” |
| GTK | 新用户进入资源下载页。技术组下载、建索引、开启、关闭和再次启用通过，保留快捷键、试打内容和个人短语 |
| 词库 | 上游下载并编译四组，得到 1,789,299 条记录、1,654,316 个编码。技术组 16,527 条。查询 github 得到 GitHub |
| 模型 | LiteASR 从远端下载。General、Context、Pro 和预览使用按清单校验的本地缓存。LiteASR 和 General 通过中文样音。Pro 仍返回 -7003，原选择保留 |
| 桌面 | niri 直连、D-Bus、XIM 均能输入。Electron 底部候选窗可命中五行，点选第五行得到“拟好” |
| 听写 | 隔离音频服务向虚拟麦克风注入合成中文样音。F8 与右 Alt 都有即时草稿，只有一次最终提交 |
| 未验证 | 其他合成器、真实麦克风、在线计费服务、其他发行版 |

## 复现

安装包后可运行 `/usr/bin/python3 -I tests/resources.py`。它使用独立临时目录。图形检查需要 niri、Xvfb、xauth、xdotool、GTK 4、D-Bus 等。Electron 检查默认使用系统 Electron 43，也可通过 DBA_ELECTRON 指定路径。以下命令在隔离桌面运行。资源页测试会下载技术组的公开词库。

```bash
tests/nested.sh tests/resource-ui.sh
tests/nested.sh tests/interaction.sh
DBA_PATH=dbus tests/nested.sh tests/interaction.sh
DBA_PATH=xim tests/nested.sh tests/interaction.sh
DBA_TEST_LAYOUT=laptop DBA_EDITOR_CASE=popup-bottom tests/nested.sh tests/electron/session.sh
DBA_TEST_ASSETS="$HOME/.local/share/doubao-arch/assets" DBA_EDITOR_CASE=aftertoggle tests/nested.sh tests/voice-fixture.sh
```

源码归档可用 `tools/source-archive.sh v2.0.1 2.0.1` 从 Git 标签重新生成。归档排除引用本身哈希的 AUR 配方，生成后请与 `packaging/aur/doubao-arch/PKGBUILD` 中的首个 SHA-256 比对。维护包时在配方目录执行 `makepkg --printsrcinfo > .SRCINFO`，然后先在干净环境验证构建。

## 启动器焦点回归

在同一个隔离的 niri 桌面，先用 Electron 输入“你好”，再以 Alt+Space 打开真实 Noctalia 启动器，在英文状态输入 abc、退格、d，确认查询变为 abd。关闭启动器后返回原编辑器，重复一次，再输入 ces 并点选第五行。

旧实现能复现错误横排。Electron 恢复焦点时没有重发原来的光标矩形，合成器仍然使用启动器最后的坐标。niri 项目中也有[同类的焦点切换报告](https://github.com/niri-wm/niri/issues/4063)。新版必要时使用真实拼音预编辑来取得更新后的矩形。若位置长期缺失且合成器支持 layer-shell，临时显示独立的竖排列表，不获取键盘焦点。收到有效位置后立即回到光标。Noctalia 独占面板的简单英文输入和退格使用原生文字编辑事件。快捷键与复杂字符留给应用处理。焦点交接清除瞬时修饰键，复用未改变的键盘映射。

在 1920×1080 的独立 niri 上，回到 942×1056 底部输入框后，候选窗的 y 范围为 795–1004。五行均可命中，点选第五项得到“测速”。5 次键盘接管只加载一次布局。启动器的偶发失灵无法在旧版稳定复现，以上为新版路径的功能检查。

安装 Noctalia、jq 和图形测试依赖后，可运行以下命令。

```bash
DBA_TEST_LAYOUT=laptop tests/nested.sh tests/launcher.sh
DBA_TEST_LAYOUT=laptop tests/nested.sh tests/late-caret.sh
```

## 2.0.1 反复删空拼音

[本机 Fcitx5 5.1.25 的经典界面实现](https://github.com/fcitx/fcitx5/blob/5.1.25/src/ui/classic/waylandinputwindow.cpp#L197-L250)在隐藏时会销毁原输入面板角色和表面。使用独立 niri 会话和 WowType 对照，三轮输入、退格删空均观察到这个过程。

新版沿用这一做法，同时在隐藏期间创建不可见的新角色，以便接收后续光标变化。靠近屏幕底部时，等待候选的第一帧和完整候选使用一致的页面高度。透明留白不接受鼠标输入。若希望完全避开合成器的输入弹窗翻转，可以在外观页启用固定位置，使用不占键盘焦点的 layer-shell 窗口。

在 1920×1080 的 niri 桌面和 942×1056 的 Electron 窗口里，不移动光标，输入 ces 后用三次退格删空，反复四轮。跟随位置均为 (147,795)，固定位置均为 (856,436)。两种方式的五个候选均可命中，删空后无残留输入区域，没有向正文提交内容。采用 ChatGPT 渲染运行时和空白测试编辑器还验证了五轮跟随定位。旧版在该隔离环境中未稳定复现真实应用的持续截断，以上结果只覆盖测试场景。

```bash
DBA_TEST_LAYOUT=laptop DBA_EDITOR_CASE=popup-repeat tests/nested.sh tests/electron/session.sh
DBA_TEST_LAYOUT=laptop DBA_EDITOR_CASE=popup-fixed tests/nested.sh tests/electron/session.sh
tests/nested.sh tests/popup-settings.sh
```
