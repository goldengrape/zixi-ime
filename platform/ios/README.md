# HL 双拼 · iPhone / iPad

iOS 17 起，0.1.3（Build 4）。SwiftUI 宿主和系统键盘扩展，使用同一 C++20 解码器和 small HLM4。支持中文双拼 10/10/7 字母布局，分号在第二行最右；底行依次为 123、表情、宽空格与回车。离线，无需完全访问。

源码预览不提供模型和 IPA。若拥有合法、兼容的原实验 small HLM4（脚本检查 46,931,900 字节模型的 SHA-256）及两张排序表 `long.hlr` 和 `short.hlr`：

```sh
cd platform/ios
HL_SMALL_MODEL=/path/to/base.hlm HL_RANK_DIR=/path/to/rank-files ./tools/assets.sh
xcodegen generate
```

Xcode 中为宿主与键盘扩展配置自己的开发组和对应 bundle ID，再安装到设备。对于已经配置合法 Apple SDK 和 Swift 交叉工具链的 Linux 机器，原构建脚本 `build.sh device` 和 `build.sh simulator` 可通过环境变量选择对应 SDK 和工具路径。

安装后在系统设置 → 通用 → 键盘 → 键盘 → 添加新键盘启用 HL 双拼。在普通文本框输入 `nihk` 空格确认「你好」。原实验验证了系统键盘和跨 App 输入；`tools/smoke.sh` 为共享 ABI 的本地验证，各设备内存和其他性能仍需真机测试。


0.1.3 首屏可放 7 个单字候选，长词按宽度排列；解码器取至 256 项，右箭头一次展开本次候选，多行纵向滚动，上箭头收起，保持原顺序。中文逗号、句号在 123 符号页；长按空格切换中英。iOS 系统地球和听写区域由系统管理。参考素材、训练语料、模型和私人安装包均不随公共源代码分发。12 mini 模拟器验证了 `nihk`、`bwj;`、标点、展开候选选择、收起和滚动。
