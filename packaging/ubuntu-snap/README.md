# HL-IME Ubuntu Snap 0.3.0-compact.6

本源码仓不提供模型及现成 Snap。以下为具备合法、对应资产后的历史构建、安装说明。

本源码对应的 .5 设置版本 新增实际 GTK 设置窗口。应用列表搜索「启发双拼设置 / HL-IME Settings」，或 HL-IME 状态菜单「设置…」，也可直接运行 `snap run hl-ime.settings`。

- 每页候选：5（默认）、7、9；所有候选仍可翻页，编号按当前页。
- 候选排列：自动（默认，当前页估算超过92半角单位才转纵排）、始终横排、始终竖排。
- 翻页键：默认逗号/句号，另选减号/等号或仅 PageUp/PageDown；候选出现时翻页，确认后可直接输入标点。PageUp/PageDown 始终有效。
- 声母简拼与混输：默认关，可选开。完整双拼、未完成音节、分段与错键纠错保留。

点保存，设置永久保存在 Snap 用户 common 目录 `data/hl-ime/settings.json` 中，退出或重新启动后仍保留；下一次尚未开始的输入生效，无须为设置重装包。打开设置前宜先确认当前输入。

此前 .3 自适应版本 是9项每页，模型、排序与此前一致。[冻结对照](../../experiments/ibus-policy-20261230/README.md)。输入确认完毕并切换英文后升级；`sudo snap revert hl-ime` 回退上一修订。


原实验使用 99.4 MB Compact C 版，所有
12 个原始文件以 `experiments/compact/lock.sha256` 校验。继续使用 IBus
前端已有的中文候选、预编辑、数字/空格确认、翻页、设置中英文/中文标点、
逐字选词和本地个人词典等功能。没有训练语料或个人输入记录随包分发。

## 安装和使用

已针对 Ubuntu 26.04 x86-64（glibc 2.43，IBus 1.5.34）构建。
需要桌面环境中的系统 IBus、Python GI 和 GTK 3。当前只支持 amd64，未验证旧版 Ubuntu。
在包所在目录执行：

```sh
sha256sum -c hl-ime_0.3.0-compact.6_amd64.snap.sha256
sudo apt install ibus python3-gi gir1.2-ibus-1.0 gir1.2-gtk-3.0
sudo snap install --dangerous --classic ./hl-ime_0.3.0-compact.6_amd64.snap
snap run hl-ime --verify nihk
```

这个本地 snap 未提交公共 Snap Store，因此需要 `--dangerous` 安装未签名包；
`--classic` 是为了让 IBus 使用宿主桌面会话与 Python GI，并允许安装钩子
注册固定的 IBus 描述文件 `/usr/share/ibus/component/hl-ime-snap.xml`。
安装与删除钩子只管理本文件，不替换其他输入法或修改 GNOME 输入源。
初次安装若设置面板没有发现新输入法，注销并重新登录。

Ubuntu 设置 → 键盘 → 输入源 → 添加输入源 → 中文（中国）→
“启发双拼 · HL-IME”。按 Super+Space 切换现有输入源。
输入 `nihk`，空格确认“你好”；输入 `bzj;` 确认“北京”；
单按 Shift 中英文切换，数字 1–5（或所设页长）或空格选词，Esc 取消，按当前所选翻页键或 PageUp/PageDown 翻页。

CLI 测试：`snap run hl-ime nihk` 或 `snap run hl-ime --interactive`。
个人词典由前端仅记录明确选择的词，位于 Snap 用户 common 目录；
密码/PIN/私密字段不处理或记录输入。不需联网。

若安装后不出现，可先检查组件文件与 IBus 主机服务，再执行
`sudo snap run hl-ime.register` 补注册，重新登录。卸载前先切换为其他输入源，
从键盘设置中移除 HL-IME，再运行 `sudo snap remove hl-ime`；
删除钩子删除原样 IBus 描述文件，不删用户自行修改的文件。

## 构建

先按 `experiments/compact/README.md` 在有训练产物的私有机器复现原锁定分发，
或使用同一已验证的 `work/compact-100mb/dist`。不在 Git 保存模型、训练数据、
个人数据库或安装包。依赖 Ubuntu26.04 的 snapd/`snap pack` 和 squashfs-tools。

```sh
packaging/ubuntu-snap/build.sh /private/path/to/compact/dist packaging/ubuntu-snap/dist
packaging/ubuntu-snap/test.sh packaging/ubuntu-snap/dist/hl-ime_0.3.0-compact.6_amd64.snap
```

打包使用 snapd 自身的 `snap pack`（无需 Snapcraft），先校验 12 个锁定源文件，再覆盖当前前端 engine.py、加入 settings.py、生成包内实际文件校验清单，
仅复制清单中的文件、IBus/CLI 启动脚本、包元数据和已有第三方许可。
Snap 元数据经 `snap pack --check-skeleton` 核对。离线能运行的 CLI、Python IBus 桥、
模型和 zstd 依赖均在包内；宿主的 Python、GI、IBus 和 Linux C/C++ 运行时由系统提供。

## 设计矩阵

| 功能需求 FR / 设计参数 DP | 锁定解码核心 | IBus 前端 | Snap 注册/打包 | 实际验证 |
|---|---:|---:|---:|---:|
| 相同的离线解码 | X | 0 | 0 | 0 |
| 桌面双拼交互 | X | X | 0 | 0 |
| 安装/卸载 | X | X | X | 0 |
| 复现实测 | X | X | X | X |

在冻结的解码核心上增添包和注册文件，不改变排名、规则或模型格式。

## 测试范围

真实 Framework 宿主的 IBus 由隔离 D-Bus 会话单独启动并从 XML 注册包中引擎；
未触碰桌面当前输入源。测试从 Snap 解包并验证全部锁定文件，
使用真实的 `IBus.InputContext` 逐键查询、候选和上屏，而非模拟候选输出。
验证“微软双拼输入法”“北京”“你好”、中文逗号、Esc、密码和私密字段旁路。
宿主 snapd 正常运行；当前测试账号无免密 sudo 权限，
未实际执行系统级 snap install、打包钩子和 GNOME 设置菜单验证。

### 2026-12-30 初版 .1 构建结果
- 文件：`hl-ime_0.3.0-compact.1_amd64.snap`，98,160,640 字节（98.16 MB）。
- SHA-256：`c851943a12fe44779fac4cc8adb335ab346ca0367e7c6ae6e867627c8a229224`。
- 解包后 12/12 锁定文件校验通过；`--verify` 通过 809/809 检查。
- 隔离真实 IBus 的组件发现、按需启动、候选、提交、标点、取消及密码/隐私字段检查通过。
- 解包后的 CLI 与先前锁定 Compact C 保持同一冻结集、单 CPU4、top9，不重新训练或选参。

| 冻结集 | 样本 | Top1 | CER |
|---|---:|---:|---:|
| 正常长句 | 3000 | 68.167% | 5.223% |
| 有前文短词 | 3000 | 93.933% | 4.562% |
| 无前文短词 | 3000 | 89.133% | 8.642% |
| 句中错键 | 1000 | 56.000% | 8.180% |
| 混输 | 1000 | 6.700% | 38.360% |

五类命中数、Top5 和字符错误数均与原 Compact C 结果一致。
逐键回放 250 句/6146 键，P50 2.115 ms、P95 6.219 ms，进程峰值 RSS 330.89 MiB。
正常长句查询 P95 7.310 ms、11,000 查询峰值 RSS 330.85 MiB。
这些是解包运行的实测，不是桌面全程延迟或电耗测量。未实际执行系统级 Snap 安装。

参考：[Snap confinement / classic](https://snapcraft.io/docs/explanation/snap-development/classic-confinement/)、
[Snap installation modes](https://snapcraft.io/docs/explanation/snap-development/install-modes/)。


### .4 设置回归

从实际新 Snap 解包验证 13/13 核心/前端文件哈希；.3 的11个未修改文件（含五模型资产与 C++ 核心）逐一相同。实际隔离 IBus：5/7/9项、自动/指定横竖排、翻页数字选词、隐私绕过；完整翻页 `ni` 的173个候选在5项和9项下逐字、顺序一致；简拼开关实时切换后纠错保留。实际 GTK3 隔离窗口改变控件、保存、新独立进程加载、重开、取消通过。测试机 当前 .3 已实际启用，.4 待用户升级验证 GNOME 应用入口。

### .5 翻页键回归

已完成原构建环境中的隔离 IBus 和 GTK 控件回归：6 项策略单元测试、三种翻页设置、实体标点键和中文逗号/句号键值、数字选词、PageUp/PageDown、保存与重启持久化均通过。当前公开仓仅同步源码与测试，不分发这些构建所使用的模型或安装包。

.6 个性化排序修复不改变模型与数据库；不再无条件置顶个人词，普通首选不学习。见[测试说明](../../experiments/personalization-20261231/README.md)。
