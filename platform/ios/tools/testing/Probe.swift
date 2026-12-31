import SwiftUI
import UIKit
@main struct Probe: App { var body:some Scene {WindowGroup {VStack(alignment:.leading){
Text("系统键盘扩展验证").font(.title)
Text(UITextInputMode.activeInputModes.map{$0.primaryLanguage ?? "nil"}.joined(separator:" | ")).font(.caption)
Field().frame(height:70);Spacer()
}.padding()}} }
final class Input: UITextField {
 override var textInputContextIdentifier:String? {"HLIME-Simulator-Probe"}
 override var textInputMode:UITextInputMode? {
   UITextInputMode.activeInputModes.first{($0.primaryLanguage ?? "").hasPrefix("zh")} ?? super.textInputMode
 }
}
struct Field:UIViewRepresentable {
 func makeUIView(context:Context)->Input { let v=Input();v.placeholder="Candidate commits appear here";v.accessibilityIdentifier="probe";v.borderStyle = .roundedRect;v.autocorrectionType = .no; DispatchQueue.main.asyncAfter(deadline:.now()+1){v.becomeFirstResponder()};return v}
 func updateUIView(_ v:Input,context:Context){}
}
