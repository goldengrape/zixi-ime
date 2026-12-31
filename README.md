# 字溪 · Zixi

**双键成字，行文如水。** 离线的微软双拼输入法，使用轻量 C++20 统计语言模型与候选排序，不依赖云端大模型。支持 Linux IBus / Fcitx5、Windows TSF、iOS/iPadOS 原生键盘。历史开发名 HL-IME，现有源码中的组件名称、包名和 bundle ID 暂不改动。

本仓为源码预览：不含训练语料、词库文件、训练后模型、排序权重或安装包。需要准备具备合法使用权的模型和相应工具链才能完整运行。第三方资源见 [来源和许可](THIRD_PARTY_NOTICES.md)，自有代码授权见 [COPYRIGHT.md](COPYRIGHT.md)。

## 功能
- 微软双拼、未完成音节、错键修正、候选选择与翻页。
- **IBus**：GTK 设置可选 5/7/9 项候选、横排/竖排/自动排列、是否开启简拼。翻页键可选逗号/句号、减号/等号或仅 PageUp/PageDown。默认 5 项、自动排列、关闭简拼和混输；候选出现时逗号/句号翻页，确认候选后正常输入标点。PageUp/PageDown 始终有效。
- **Fcitx5**：C++ 插件，9 项、自动排列，支持本地词库。
- **Windows**：原生 x64/x86 TSF。
- **iPhone/iPad**：SwiftUI 宿主及系统键盘扩展，支持 iOS 17+、中文标点、中英文切换，无须完全访问。

## 性能

同一组冻结长句、Linux CPU 实验：

| 配置 | 完整部署 MB | Top1 | 字符错误率 CER | 每键 P95 |
|---|---:|---:|---:|---:|
| Small | 47.45 | 46.23% | 11.18% | 4.18 ms |
| Compact C | 99.40 | 68.17% | 5.22% | 5.94 ms |
| Medium | 512.73 | 70.43% | 4.74% | 7.03 ms |
| Main | 816.05 | 71.33% | 4.54% | 7.60 ms |

Compact C 在 100 MB 完整部署目标内保留 Medium 长句首选命中数的 96.78%。[完整指标定义与测量口径](docs/BENCHMARKS.md)。上述是历史开发机实验，不是手机真机成绩。

## 从源码开始

Linux C++20：

```sh
make -C outputs/hl-ime -j4 all
# 以下需要合法自备、格式兼容的 HLM4 模型
outputs/hl-ime/hl_ime_cpp /path/to/base.hlm --verify --top 3 nihk
```

`nihk` 对应「你好」，`bzj;` 对应「北京」。

[构建说明](docs/BUILD.md) · [用户需求](docs/URD.md)

| 路径 | 内容 |
|---|---|
| [outputs/hl-ime/src](outputs/hl-ime/src) | C++ 解码器、模型格式、C ABI |
| [outputs/hl-ime/train](outputs/hl-ime/train) | 词库处理、N-gram 训练、校准 |
| [outputs/hl-ime/bench](outputs/hl-ime/bench) | 评测脚本 |
| [experiments/compact](experiments/compact) | 压缩算法及实验结果 |
| [outputs/hl-ime/ibus](outputs/hl-ime/ibus) | IBus 前端及设置 |
| [packaging/ubuntu-snap](packaging/ubuntu-snap) | Snap 构建 |
| [packaging/fcitx5](packaging/fcitx5) | Fcitx5 及 DEB |
| [packaging/windows](packaging/windows) | Windows TSF |
| [platform/ios](platform/ios) | SwiftUI 与键盘扩展 |
