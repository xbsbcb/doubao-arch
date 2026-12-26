# 第三方内容

[本项目的 NCMIT 许可](../LICENSE)只适用于本项目原创的适配代码和文档。项目由社区独立维护，与豆包或字节跳动没有隶属、代理或官方授权关系。代码使用[非商业 MIT 衍生许可](https://github.com/craftxbox/ncmit)。第三方程序、数据和商标归其各自权利人所有。

| 内容 | 获取方式与说明 |
|---|---|
| 豆包输入法 macOS 版 1010305 | 构建时直接从上游 CDN 取得指定版本，按清单校验后在本机取出 Intel 组件及基础词典。请在使用前阅读[官方产品页](https://shurufa.doubao.com/pc)所列协议。 |
| LiteASR、General、Pro、Context | 可选。点击下载后从上游资源服务获取，版本和 SHA-256 见 `packaging/models.json`。这些组件不适用本项目许可证。 |
| 实时预览 | 使用 [sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx) 与 [Zipformer 流式中文模型](https://github.com/k2-fsa/sherpa-onnx/releases/tag/asr-models)。运行库和模型分别安装。 |
| 扩展词库 | [白霜拼音](https://github.com/gaboolic/rime-frost) 和[雾凇拼音](https://github.com/iDvel/rime-ice) 保留 GPL-3.0 许可，[THUOCL](https://github.com/thunlp/THUOCL) 保留 MIT 许可。原始链接和校验值见 `dictionaries/sources.json`。安装时在个人目录附带所选来源的许可文本。 |
| 拼音转换 | 构建时从 PyPI 下载 [pypinyin](https://github.com/mozillazg/python-pinyin) 的纯 Python 发布件。原许可保存在 `/usr/share/licenses/doubao-arch/LICENSE.pypinyin`。 |
| Wayland 协议 | [wlr-layer-shell](https://github.com/swaywm/wlr-protocols/blob/master/unstable/wlr-layer-shell-unstable-v1.xml) 仅改了一个与 C++ 关键字冲突的参数名。三份 XML 自带各自的版权与许可声明，安装到 `/usr/share/licenses/doubao-arch/`。 |

仓库和 GitHub Release 不提供豆包的程序、基础词典、语音权重或第三方生成索引。构建产物包含第三方组件，请勿以本项目许可证转发。归档地址失效或文件校验不通过时应暂停安装，核实上游版本后再更新适配。
