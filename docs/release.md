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

源码归档可用 `tools/source-archive.sh v2.0.0 2.0.0` 从 Git 标签重新生成。归档排除引用本身哈希的 AUR 配方，生成后请与 `packaging/aur/doubao-arch/PKGBUILD` 中的首个 SHA-256 比对。维护包时在配方目录执行 `makepkg --printsrcinfo > .SRCINFO`，然后先在干净环境验证构建。
