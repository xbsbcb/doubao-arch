# 豆包输入法 · Arch Linux 社区适配版

在 **x86_64 Arch Linux** 上用本地拼音，按需下载离线听写、上下文模型和四组常用词库。无需 Wine。已在 niri 的 Wayland 会话中验证，提供 GTK 设置界面和 Fcitx5 切换。

本项目由社区独立维护。构建时会从[豆包输入法官方源](https://shurufa.doubao.com/pc)下载指定的 macOS 安装包，在本机提取适配所需的 Intel 组件与基础拼音词典。请先阅读[第三方内容与许可](docs/third-party.md)。仓库没有收录这些组件或模型权重。

## 安装

需要 Arch 的 `base-devel`、`git` 和运行中的 systemd 用户会话。用普通用户执行。首次构建会下载约 192 MiB 的上游安装包，建议留出 2 GiB 临时空间。**目前尚未上架公共 AUR**，以下两种方法任选一种。

### 用 paru 从 GitHub 安装

```bash
git clone https://github.com/xbsbcb/doubao-arch.git
cd doubao-arch/packaging/aur/doubao-arch
paru -Bi .
```

只想构建时使用 `paru -B .`。也可以在该目录检查 `PKGBUILD` 后运行 `makepkg -si`。只有软件包安装与系统依赖需要 pacman 授权。安装后执行 `systemctl --user daemon-reload`，再从应用菜单打开 **豆包输入法**，或运行 `doubao-arch`。

### 将 GitHub 仓库加入 paru

如希望随时用包名安装或更新，请将下列内容放在个人 `~/.config/paru/paru.conf` 的末尾。已有设置予以保留。若是新建文件，可先在第一行写入 `Include = /etc/paru.conf`。

```ini
[doubao-community]
Url = https://github.com/xbsbcb/doubao-arch.git
Path = packaging/aur
Depth = 2
```

```bash
paru -Sy --pkgbuilds
paru -Si --pkgbuilds doubao-arch
paru -S doubao-community/doubao-arch
```

这个配置只让 paru 从本项目的 Git 仓库发现构建配方。安装前请审阅配方和变更。无需添加 pacman 二进制仓库、导入签名密钥或关闭校验。

## 第一次使用

1. 在设置窗口选择 **豆包直连**。如需登录时自动启动，勾选 **登录时启用豆包**。安装本身不会切换当前输入法，也不会重写桌面配置。
2. 在试打框中输入 `nihao`，按空格得到“你好”。基础拼音无需下载语音或扩展词库。
3. 打开 **资源下载**。点击 **一键配置常用词库** 获取通用和技术组，或选择 **配置全部词库**。也可以单独下载。启用立即生效，之后可在 **键盘输入** 里逐组关闭。
4. 需要语音时，选择 **LiteASR** 或 **General** 的 **下载并启用**。推荐先试 LiteASR。要让语音参考近期专名，可再安装 **General** 和 **Context**。下载时显示进度，可以取消并重试。
5. 想边说边看草稿，先通过 `paru -S python-sherpa-onnx` 安装可选的 Python 运行库，再下载 **实时预览** 模型。若预览不可用，仍可在停录后上屏。最终文本使用所选的豆包语音模型。

| 可选资源 | 下载量 | 用途 |
|---|---:|---|
| LiteASR | 177 MiB | 轻量离线听写 |
| General 1.8 | 442 MiB | 通用离线听写和热词 |
| Context 1.1 | 103 MiB | 提取当前输入框内近期输入的专名，辅助拼音和 General 听写 |
| 实时预览 | 20 MiB | 中文流式草稿，额外需要 python-sherpa-onnx |
| Pro 1.5 | 1.38 GiB | 只提供下载与手动验证。当前运行库验证返回 -7003，无法启用 |

通用组含白霜基础词、复合词、热词和成语。技术组含计算机、AI 和中英混输。专业组覆盖理工、医学、财经、法律和人文。生活组含地名、饮食、体育和游戏。来源包括白霜拼音、雾凇和清华 THUOCL。此版全部安装后的索引有 **1,789,299** 条不同的编码与词语组合，组间有重叠。词库下载无需 API Key。常用语页中的个人短语优先。

## 快捷键与桌面

| 默认操作 | 按键 |
|---|---|
| 中英文切换 | 轻按 Shift 或 Ctrl + 空格 |
| 按住说话 | 右 Alt，松开结束 |
| 点按录音 | Ctrl + Alt + V，再按结束，可在快捷键页改成 F8 |
| 选词 | 空格、数字 1–5 或点选 |
| 取消 | Esc |
| 切换到 Fcitx5 或切回豆包 | 运行 `doubao-arch toggle`，可在桌面设置中绑定全局快捷键 |

niri 用户在设置页保存一次后，可在 `~/.config/niri/config.kdl` 中加入 `include "../doubao-arch/shortcut.kdl"`。默认组合是 Super + Ctrl + 空格。有旧版受管切换区块时请避免重复绑定。其他桌面的全局按键请绑定到同一切换命令。

直连需要合成器提供 `zwp_input_method_manager_v2` 与 `zwp_virtual_keyboard_manager_v1`。程序在交接前检查这两项，缺少协议时保留原输入法。**niri 以外的桌面未逐一验证**，没有独立的原生 Xorg 会话前端。程序还处理 XWayland 的 XIM 和常用的 Fcitx D-Bus 客户端。第三方应用是否重连取决于其输入协议。手动启动的其他输入法请先自行退出，程序不会杀死未知进程。

本地语音要求可用的 PulseAudio 或 PipeWire Pulse 默认麦克风。最长每次一小时。离线模式不需要云端账号。在线 Seed ASR 需要 `python-websockets`、自备火山引擎 API Key 和明确授权，会发送录音，可能产生费用。

## 命令与数据

```bash
doubao-arch status
doubao-arch query nihao
doubao-arch resources list
doubao-arch resources install lite
doubao-arch resources install context
doubao-arch resources install common tech
doubao-arch resources install all
doubao-arch login on
doubao-arch fcitx5
```

`resources get` 只缓存并校验下载，不切换配置。将 `get` 改为 `install` 可以复用缓存并启用。模型按次选择一个，词库可一次选择多个。下载失败不切换为云端。词库在个人目录生成，下载完成前保持旧索引可用。

- 设置默认位于 `~/.config/doubao-arch/`，密钥单独保存在用户私有文件中。
- 可选资源默认位于 `~/.local/share/doubao-arch/assets/`。也支持 `XDG_CONFIG_HOME` 和 `XDG_DATA_HOME`。
- 软件包安装在 `/usr`。旧版手动安装的 `~/.local/bin/doubao-arch` 或同名用户服务可能优先于系统包，升级前请备份并检查 `type -a doubao-arch` 与 `systemctl --user cat doubao-arch.service`。
- 卸载前先执行 `doubao-arch login off` 和 `doubao-arch fcitx5`，再用 `sudo pacman -R doubao-arch`。个人设置和下载资源会保留，如曾手动加入 niri 的 include，卸载时请同时去掉。

## 开发与许可

[构建与验证记录](docs/release.md) · [第三方说明](docs/third-party.md) · [版本发布](https://github.com/xbsbcb/doubao-arch/releases)

原创适配代码采用 [NCMIT 非商业许可](LICENSE)。豆包原版程序、语音模型、词库、Wayland 协议和其他依赖适用各自的许可。本项目不提供原版账号同步或原版全部云端功能。

### 兼容性说明

Codex 和 ChatGPT 在切回窗口时有时不会重新发送光标位置。此时程序会使用正常的拼音预编辑重新获取坐标。如果暂时无法定位，在支持 layer-shell 的桌面会显示一个不抢焦点的竖排候选窗，等坐标恢复后再跟随光标。详细步骤见[启动器焦点回归](docs/release.md#启动器焦点回归)。

从 2.0.1 开始，每次删空拼音都会释放这轮使用的候选窗。下一轮重新定位，底部首帧就按五行预留高度。默认仍跟随光标。若遇到底边截断，打开 **设置 → 外观 → Codex / ChatGPT 候选窗固定在屏幕中央**，点击 **保存设置**，下一次拼音就会在当前屏幕中央显示。关闭开关即可恢复跟随。此选项只针对 niri 下的 Codex 和 ChatGPT，不影响其他应用或语音输入。
