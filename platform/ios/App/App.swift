import SwiftUI
@main struct HLKeyboardApp: App {
    var body: some Scene { WindowGroup { Guide() } }
}
private struct Guide: View {
    @State private var sample = ""
    var body: some View {
        NavigationStack { Form {
            Section("HL-IME  ·  微软双拼") {
                Label("离线中文输入", systemImage: "keyboard")
                Text("添加后，可以在备忘录、信息和其他允许第三方键盘的 App 中使用。无需打开「允许完全访问」。")
            }
            Section("启用键盘") {
                Text("1. 打开「设置 → 通用 → 键盘 → 键盘 → 添加新键盘」。")
                Text("2. 在第三方键盘里选择 HL 双拼。")
                Text("3. 点下方试写框，长按地球键选择 HL 双拼。")
            }
            Section("试写") {
                TextField("输入 nihk，首选应为「你好」", text: $sample, axis: .vertical)
                    .lineLimit(2...5).accessibilityIdentifier("practice")
                Text("空格选首项，点右侧箭头可展开全部候选；点 123 输入逗号、句号等标点。; 是微软双拼 ing 韵母编码。长按空格切换中英，地球键切换其他键盘。")
            }
            Section("隐私") {Text("词库保存在本机。候选只参考光标前最多 32 个字符。输入不会上传，也不会被本键盘写入日志。")}
        }.navigationTitle("HL 双拼") }
    }
}
