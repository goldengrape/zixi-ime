# 启发双拼 · Fcitx5 版

Ubuntu 26.04 amd64 原生 Fcitx5 插件。与 IBus Snap 使用相同的离线 Compact 模型；安装不更改默认输入法、不停止 IBus/Fcitx5、不修改 Cassotis 或双拼配置。Fcitx5 和 IBus 可同时安装，但应选择一套作为桌面输入框架。

本仓不提供现成 DEB 或模型。使用合法自备资产构建后，安装 DEB（不是 Snap），再在已使用 Fcitx5 的会话里重新加载 Fcitx5，运行配置工具，取消「仅显示当前语言」并添加「启发双拼 · HL-IME」。通过现有 Fcitx5 快捷键切换；若当前在 IBus，会话切换前应保存工作。

```bash
sudo apt install ./hl-ime-fcitx5_0.3.0+compact.2_amd64.deb
fcitx5-configtool
```

- 完整双拼和错键纠正保留，声母简拼/声母与双拼混输关闭。未完成的双拼音节仍显示候选。
- 一页最多 9 项。短词横排；可见页估算宽度超过 92 个半角单位，给 Fcitx5 发纵排提示。结果、候选编号和翻页均不变。支持空格、数字、点击选词，PageUp/PageDown 或 -/= 翻页，Esc 取消。单按 Shift 切换中英文。
- 密码/敏感输入框透传，不读取上下文、不学习。个人词仅记录显式选词及已确认的分段组词；本地 SQLite 不保存前文。数据库格式与 IBus 兼容，但 Fcitx5 默认使用用户数据目录，IBus Snap 默认使用 SNAP_USER_COMMON 下的目录；不会自动共享或迁移词库。Windows、iOS 不受此更改影响。
- 卸载：`sudo apt remove hl-ime-fcitx5`。包管理器不删除个人词库。

## 复现

需要 Ubuntu 26.04 的 Fcitx5 开发包、CMake、C++20、GLib、SQLite3 和 Zstd：
```bash
sudo apt install cmake g++ pkg-config libfcitx5core-dev libfcitx5config-dev \
  libfcitx5utils-dev libglib2.0-dev libsqlite3-dev libzstd-dev
./packaging/fcitx5/build-deb.sh /path/to/locked/compact/dist /path/to/output
./packaging/fcitx5/test.sh /path/to/output/hl-ime-fcitx5_0.3.0+compact.2_amd64.deb
```
构建脚本校验先前已测试的 Compact 模型五个文件；不重新训练，不使用专家表。测试从 .deb 解包并通过独立的 Fcitx5 D-Bus 会话验证候选、横/竖排提示、上屏、翻页及隐私；需要 `python3-gi` 和 `dbus-run-session`。GNOME/KDE/应用自行绘制候选栏时，最终样式取决于客户端对布局提示的支持。

0.3.0+compact.2：个性化排序与 IBus .6 使用相同规则，不再将最近个人词无条件置顶。旧词库和模型保留。
