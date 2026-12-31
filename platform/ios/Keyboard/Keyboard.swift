import UIKit
import SwiftUI

private struct Word: Identifiable {
    let id: Int
    let used: Int
    let text: String
}
private final class Decoder {
    let handle: UnsafeMutableRawPointer
    init?(_ bundle: Bundle) {
        guard let path = bundle.path(forResource:"base",ofType:"hlm"),
              let l = bundle.path(forResource:"long",ofType:"hlr"),
              let s = bundle.path(forResource:"short",ofType:"hlr"),
              let h = hl_create(path,nil,l,s,nil,0) else {return nil}
        handle=h
    }
    deinit {hl_destroy(handle)}
    func lookup(_ code: String, left: String) -> [Word] {
        guard let p = hl_query(handle,code,left,9,1) else {return []}
        return String(cString:p).components(separatedBy:"\n").dropFirst().enumerated().compactMap { i,row in
            let f=row.split(separator:"\t", maxSplits:2)
            guard f.count==3,let n=Int(f[0]),n>0,n<=code.utf8.count,!f[2].isEmpty else {return nil}
            return Word(id:i,used:n,text:String(f[2]))
        }
    }
}
@MainActor private final class Board: ObservableObject {
    weak var owner: HLKeyboardController?
    @Published private(set) var keys=""
    @Published private(set) var words=[Word]()
    @Published var english=false
    @Published var symbols=false
    @Published var moreSymbols=false
    @Published var shift=false
    @Published var failure=false
    private var engine:Decoder?
    private var editing=false
    private var prior: String?
    private var following: String?
    private func context() -> String? {
        owner?.textDocumentProxy.documentContextBeforeInput.map { String($0.suffix(32)) }
    }
    private func rememberCursor() {
        prior=context()
        following=owner?.textDocumentProxy.documentContextAfterInput.map {String($0.prefix(16))}
    }
    private func edit(_ body: ()->Void) {
        editing=true
        body()
        rememberCursor()
        editing=false
    }
    private func insert(_ text:String) {edit {owner?.textDocumentProxy.insertText(text)}}
    func cursorChanged() {
        guard !editing, !keys.isEmpty else {return}
        let next=owner?.textDocumentProxy.documentContextAfterInput.map {String($0.prefix(16))}
        if context() != prior || next != following {clear()}
    }
    func open() {
        guard engine==nil,!failure else {return}
        engine=Decoder(Bundle(for: HLKeyboardController.self))
        failure=(engine==nil)
        if failure {english=true}
        rememberCursor()
    }
    func clear() {keys=""; words=[]; if let h=engine?.handle {hl_reset(h)};rememberCursor()}
    func close() {clear(); engine=nil}
    func refresh() {
        guard !keys.isEmpty else {words=[];return}
        words=engine?.lookup(keys,left:context() ?? "") ?? []
    }
    func tap(_ key:String) {
        if english || symbols {punctuation(shift ? key.uppercased():key);shift=false}
        else if shift {punctuation(key.uppercased());shift=false}
        else if keys.utf8.count<64 {
            if keys.isEmpty {rememberCursor()}
            keys+=key;refresh()
        }
    }
    func pick(_ word:Word) {
        guard !keys.isEmpty,word.used>0,word.used<=keys.count else{return}
        keys=String(keys.dropFirst(word.used));insert(word.text);refresh()
    }
    func flushRaw() {if !keys.isEmpty {let raw=keys;clear();insert(raw)}}
    func commitAll() {
        // Select candidates until every pending code is consumed. Only unmatched code is literal.
        while !keys.isEmpty {
            guard let first=words.first,first.used>0,first.used<=keys.count else {flushRaw();break}
            pick(first)
        }
    }
    func punctuation(_ text:String) {commitAll();insert(text)}
    func erase() {
        if keys.isEmpty {edit {owner?.textDocumentProxy.deleteBackward()}}
        else {keys.removeLast();refresh()}
    }
    func space() {
        if let first=words.first {pick(first)}
        else if !keys.isEmpty {flushRaw()} else {insert(" ")}
    }
    func enter(){if !keys.isEmpty {commitAll()} else {insert("\n")}}
    func language(){commitAll();if !failure {english.toggle()};symbols=false;moreSymbols=false;shift=false}
    func toggleSymbols(){commitAll();symbols.toggle();moreSymbols=false;shift=false}
}
@MainActor @objc(HLKeyboardController) final class HLKeyboardController: UIInputViewController {
    private let board=Board()
    private var host:UIHostingController<Pad>?
    private var heightConstraint:NSLayoutConstraint?
    override func viewDidLoad() {
        super.viewDidLoad()
        board.owner=self
        let h=UIHostingController(rootView:Pad(board:board));host=h
        addChild(h);h.view.translatesAutoresizingMaskIntoConstraints=false;view.addSubview(h.view)
        NSLayoutConstraint.activate([h.view.leadingAnchor.constraint(equalTo:view.leadingAnchor),h.view.trailingAnchor.constraint(equalTo:view.trailingAnchor),h.view.topAnchor.constraint(equalTo:view.topAnchor),h.view.bottomAnchor.constraint(equalTo:view.bottomAnchor)])
        let height=view.heightAnchor.constraint(equalToConstant:256);height.priority = .required;height.isActive=true;heightConstraint=height
        h.didMove(toParent:self)
    }
    override func viewWillAppear(_ animated:Bool){super.viewWillAppear(animated);board.open()}
    override func viewDidDisappear(_ animated:Bool){super.viewDidDisappear(animated);board.close()}
    override func viewWillLayoutSubviews(){
        super.viewWillLayoutSubviews()
        let landscape=view.window?.windowScene?.interfaceOrientation.isLandscape == true
        heightConstraint?.constant = landscape ? 206 : 256
    }
    override func textDidChange(_ textInput:UITextInput?){super.textDidChange(textInput);board.cursorChanged()}
    override func selectionDidChange(_ textInput:UITextInput?){super.selectionDidChange(textInput);board.cursorChanged()}
}
private struct Globe: UIViewRepresentable {
    weak var owner:HLKeyboardController?
    func makeUIView(context:Context)->UIButton {
        let b=UIButton(type:.system);b.setImage(UIImage(systemName:"globe"), for:.normal)
        b.accessibilityLabel="切换键盘"
        if let owner {b.addTarget(owner,action:#selector(UIInputViewController.handleInputModeList(from:with:)),for:.allTouchEvents)}
        return b
    }
    func updateUIView(_ v:UIButton,context:Context){}
}

private struct Pad:View {
    @ObservedObject var board:Board
    @Environment(\.colorScheme) private var theme
    @State private var page = 0
    @State private var showGlobe = false
    private var perPage:Int {
        let n=board.words.map { $0.text.count }.max() ?? 0
        return n <= 3 ? 3 : (n <= 6 ? 2 : 1)
    }
    private var pageCount:Int {max(1,(board.words.count+perPage-1)/perPage)}
    private var currentPage:Int {min(page,pageCount-1)}
    private var visible:[Word] {Array(board.words.dropFirst(currentPage*perPage).prefix(perPage))}
    private var background:Color {Color(uiColor:theme == .dark ? UIColor(red:0.18,green:0.18,blue:0.19,alpha:1):UIColor(red:0.84,green:0.85,blue:0.88,alpha:1))}
    private func cap(_ special:Bool)->Color {
        Color(uiColor:theme == .dark ? (special ? UIColor(white:0.26,alpha:1):UIColor(white:0.36,alpha:1)):(special ? UIColor(red:0.68,green:0.70,blue:0.74,alpha:1):UIColor.white))
    }
    private func key(_ label:String, width:CGFloat, height:CGFloat, special:Bool=false, icon:String?=nil, accessibility:String?=nil, size:CGFloat=21, _ action:@escaping ()->Void)->some View {
        Button(action:action){
            ZStack {
                RoundedRectangle(cornerRadius:5).fill(cap(special))
                    .shadow(color:.black.opacity(theme == .dark ? 0.22:0.20),radius:0,x:0,y:1)
                    .padding(.horizontal,3.2).padding(.vertical,5.5)
                if let icon {Image(systemName:icon).font(.system(size:size,weight:.regular))}
                else {Text(label).font(.system(size:size,weight:.regular)).lineLimit(1).minimumScaleFactor(0.72)}
            }.frame(width:max(1,width),height:height).contentShape(Rectangle())
        }.buttonStyle(KeyPressStyle()).accessibilityLabel(accessibility ?? label)
    }
    private func letter(_ keyValue:String,width:CGFloat,height:CGFloat)->some View {
        let label=board.shift && !board.symbols ? keyValue.uppercased():keyValue
        return key(label,width:width,height:height){board.tap(keyValue)}
    }
    private var candidates:some View {
        HStack(spacing:1) {
            if board.keys.isEmpty {
                Text(board.failure ? "词库未加载 · 英文直输":(board.english ? "ABC":"微软双拼"))
                    .font(.system(size:13)).foregroundStyle(.secondary).padding(.leading,7)
                Spacer()
            } else {
                Text(board.keys).font(.system(size:13,design:.monospaced)).lineLimit(1)
                    .truncationMode(.head).frame(width:53)
                ForEach(visible){word in
                    Button {board.pick(word);page=0} label:{
                        Text(word.text).font(.system(size:17,weight:word.id==0 ? .semibold:.regular))
                            .lineLimit(1).minimumScaleFactor(0.8)
                            .frame(maxWidth:.infinity,maxHeight:.infinity).contentShape(Rectangle())
                    }.buttonStyle(.plain).accessibilityIdentifier("candidate-\(word.id)")
                }
                if pageCount>1 {
                    Button {page=(currentPage+1)%pageCount} label:{
                        Image(systemName:"chevron.right").font(.system(size:15,weight:.medium)).frame(width:30,height:34)
                    }.buttonStyle(.plain).accessibilityLabel("下一页候选")
                }
            }
        }.frame(maxWidth:.infinity).onChange(of:board.keys){_,_ in page=0}
    }
    private func row(_ labels:String,pitch:CGFloat,h:CGFloat)->some View {
        HStack(spacing:0){ForEach(Array(labels).map(String.init),id:\.self){letter($0,width:pitch,height:h)}}
            .frame(maxWidth:.infinity,alignment:.center)
    }
    private func thirdRow(_ labels:String,width:CGFloat,pitch:CGFloat,h:CGFloat)->some View {
        let edge=(width-7*pitch)/2
        return HStack(spacing:0){
            if board.symbols {
                key(board.moreSymbols ? "123":"#+=",width:edge,height:h,special:true,size:15){board.moreSymbols.toggle()}
            } else {
                key("⇧",width:edge,height:h,special:!board.shift,icon:board.shift ? "shift.fill":"shift",accessibility:"Shift",size:20){board.shift.toggle()}
            }
            ForEach(Array(labels).map(String.init),id:\.self){letter($0,width:pitch,height:h)}
            key("⌫",width:edge,height:h,special:true,icon:"delete.left",accessibility:"退格",size:20){board.erase()}
        }
    }
    private func bottomRow(width:CGFloat,pitch:CGFloat,h:CGFloat)->some View {
        let globeWidth=showGlobe ? 0.94*pitch:0
        let modes=1.12*pitch, punct=0.84*pitch, code=0.90*pitch, language=0.86*pitch, enter=1.39*pitch
        let space=max(42,width-globeWidth-modes-2*punct-code-language-enter)
        return HStack(spacing:0){
            if showGlobe {
                Globe(owner:board.owner).frame(width:globeWidth,height:h)
                    .background(cap(true),in:RoundedRectangle(cornerRadius:5)).padding(.vertical,4)
                    .frame(height:h)
            }
            key(board.symbols ? "ABC":"123",width:modes,height:h,special:true,size:15){board.toggleSymbols()}
            key(board.english ? "英":"中",width:language,height:h,special:true,accessibility:"中英切换",size:15){board.language()}
            key(board.english ? ",":"，",width:punct,height:h,accessibility:"逗号",size:21){board.punctuation(board.english ? ",":"，")}
            key(board.english ? "space":"空格",width:space,height:h,size:15){board.space()}
            key(board.english ? ".":"。",width:punct,height:h,accessibility:"句号",size:21){board.punctuation(board.english ? ".":"。")}
            // The ASCII semicolon is a code key for the ing final, not Chinese punctuation.
            key(";",width:code,height:h,accessibility:!board.symbols && !board.english ? "分号 双拼编码":"英文分号",size:19){
                if board.symbols || board.english {board.punctuation(";")} else {board.tap(";")}
            }
            key("换行",width:enter,height:h,special:true,icon:"return",accessibility:"换行",size:19){board.enter()}
        }.frame(width:width,height:h)
    }
    var body:some View {
        GeometryReader {g in
            let width=max(1,g.size.width-6)
            let pitch=width/10
            let bar=min(47,max(31,g.size.height*0.182))
            // Center the bottom cap slightly below the last slot, as the system keyboard does.
            let h=(g.size.height-bar+4)/4
            VStack(spacing:0){
                candidates.frame(height:bar)
                row(board.symbols ? (board.moreSymbols ? "[]{}#%^*+=":"1234567890"):"qwertyuiop",pitch:pitch,h:h)
                row(board.symbols ? (board.moreSymbols ? "_-\\|~<>￥€":"－／：；（）＄＆＠"):"asdfghjkl",pitch:pitch,h:h)
                thirdRow(board.symbols ? (board.moreSymbols ? "·…《》?!’":"，。？！、'\u{0022}"):"zxcvbnm",width:width,pitch:pitch,h:h)
                bottomRow(width:width,pitch:pitch,h:h)
            }.padding(.horizontal,3)
        }.background(background).foregroundStyle(.primary)
            .onAppear {showGlobe=board.owner?.needsInputModeSwitchKey ?? true}
    }
}
private struct KeyPressStyle:ButtonStyle {
    func makeBody(configuration:Configuration)->some View {
        configuration.label.opacity(configuration.isPressed ? 0.72:1)
    }
}
