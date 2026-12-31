# 第三方来源与许可

本仓仅提供开发源码，下列训练数据、第三方词库、权重和二进制均未随仓分发。既有模型使用过以下资源。其原许可证文本保留于 [outputs/hl-ime/licenses](outputs/hl-ime/licenses/)。

| 资源 | 原来源与版本 | 许可 |
|---|---|---|
| 雾凇拼音 | [iDvel/rime-ice](https://github.com/iDvel/rime-ice/tree/1b6b7d8f02889df9a7fb17e6597bcb4b3835c8f9) | [GPL-3.0-only](https://github.com/iDvel/rime-ice/blob/1b6b7d8f02889df9a7fb17e6597bcb4b3835c8f9/LICENSE)，上游词库署名见 [原 Credits](outputs/hl-ime/licenses/rime-ice-credits.md) |
| jieba | [fxsjy/jieba](https://github.com/fxsjy/jieba/tree/67fa2e36e72f69d9134b8a1037b83fbb070b9775) | MIT，词性字典 |
| LCCC | [silver/lccc](https://huggingface.co/datasets/silver/lccc/tree/5bd582fa28cd7143f2f9c852e08e23089d677c44)；[原作者项目](https://github.com/thu-coai/CDial-GPT) | 数据卡标注 MIT |
| FineWeb2 | [HuggingFaceFW/fineweb-2](https://huggingface.co/datasets/HuggingFaceFW/fineweb-2/tree/af9c13333eb981300149d5ca60a8e9d659b276b9) | [ODC-By 1.0](https://opendatacommons.org/licenses/by/1-0/)，受 Common Crawl 条款约束 |

历史模型直接写入了整理后的雾凇词条、读音等数据，同时用语料估计统计参数。若分发模型，需随附相应的授权和署名，并处理 GPL 对应源的提供及其他上游条款。公共模型、安装器及商业发行的全部许可条件尚未确认。

构建工具依各平台使用 IBus、GTK、Fcitx5、GLib、SQLite、Python、[Zstandard](https://github.com/facebook/zstd)、Apple Swift/SDK、Windows SDK、[Inno Setup](https://jrsoftware.org/isinfo.php)。本仓不提供其二进制、签名或 SDK。对照评测工具亦未随仓提供代码或模型。所有第三方资源继续遵循上游各自许可。
