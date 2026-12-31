# 构建

Linux C++20 环境可以只编译程序与训练工具，不需模型或语料：

```sh
make -C outputs/hl-ime -j4 all
make -C outputs/hl-ime -j4 train
```

若有合法自备且符合 HLM4 格式的模型：

```sh
outputs/hl-ime/hl_ime_cpp /path/to/base.hlm --verify --top 3 nihk
```

Compact 需要 Zstandard 开发库与对应模型/附表：

```sh
make -C outputs/hl-ime clean
make -C outputs/hl-ime -j4 all CPPFLAGS=-DHL_COMPACT LDFLAGS=-lzstd
p=/path/to/compact-model
outputs/hl-ime/hl_ime_cpp "$p/base.hlm" --assoc "$p/skip.hla" \
  --classes "$p/class.hlc" --rank "$p/long.hlr" \
  --short-rank "$p/short.hlr" --verify --top 9 nihk
```

安装系统 Python、GI 和 IBus 后可进行与模型无关的策略测试：

```sh
/usr/bin/python3 -B outputs/hl-ime/tests/test_ibus_policy.py
```

各端历史构建方法：[IBus Snap](../packaging/ubuntu-snap/README.md)、[Fcitx5](../packaging/fcitx5/README.md)、[Windows TSF](../packaging/windows/README.md)、[iOS](../platform/ios/README.md)。

原桌面打包脚本保留文件清单和精确哈希检查，部分步骤需自备原实验的模型、权重和程序。公开仓不含这些资产；不要修改校验值以把其他构建冒充原实验版本。不同资源的训练、测试及公共分发遵循各来源许可。
