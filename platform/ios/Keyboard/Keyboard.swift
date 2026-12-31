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
        guard let p = hl_query(handle,code,left,256,1) else {return []}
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
    @Published var emoji=false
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
    func choose(_ word:Word) {
        if keys.isEmpty && word.used==0 {insert(word.text)}
        else {pick(word)}
    }
    func language(){commitAll();if !failure {english.toggle()};symbols=false;moreSymbols=false;emoji=false;shift=false}
    func toggleSymbols(){commitAll();symbols.toggle();emoji=false;moreSymbols=false;shift=false}
    func toggleEmoji(){commitAll();emoji.toggle();symbols=false;moreSymbols=false;shift=false}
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
        let width=max(320,view.bounds.width)
        heightConstraint?.constant = landscape ? 206 : min(330,width * 800/1125)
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


// Measurements of the official Chinese double-pinyin layout, normalized to
// reference width 1125. No reference photo is shipped with the app.
private struct KeyRect {
    let x:CGFloat, y:CGFloat, w:CGFloat, h:CGFloat
}
private struct BoardGeometry {
    let scale:CGFloat, top:CGFloat, height:CGFloat
    init(_ size:CGSize) {
        // On phone portrait, exact proportional geometry. On width/height
        // constrained landscape, retain horizontal order and compress rows.
        let width=max(1,size.width)
        scale=width/1125
        height=min(size.height,800*scale)
        top=max(0,size.height-height)
    }
    var vertical:CGFloat {height/800}
    func pos(_ r:KeyRect)->CGPoint {CGPoint(x:(r.x+r.w/2)*scale,y:top+(r.y+r.h/2)*vertical)}
    var head:CGFloat {159*vertical}
    static let x:[CGFloat]=[20,130,240,351,461,572,682,792,903,1013]
    static let row3:[CGFloat]=[185,296,406,516,627,737,848]
}
private struct Pad:View {
    @ObservedObject var board:Board
    @Environment(\.colorScheme) private var theme
    @State private var expanded=false
    @State private var page=0
    @State private var showGlobe=false

    private let common=["我","你","在","这","都","但","用","如果","再","是","我们","可以","有","不","然后","比如"]
    private let emojiList=["😀","😊","😂","🥰","😍","😅","🤔","🙃","👍","👏","🙏","❤️","🎉","✨","🌞","🌙","🌷","🍀","☕","🍰","🐱","🐶","🐼","🦊","🌍","🚀","🎵","📚","💡","✅"]
    private var candidates:[Word] {
        if board.emoji || board.symbols || board.english || board.failure {return []}
        if !board.keys.isEmpty {return board.words}
        // Local starter shortcuts, not fabricated model predictions.
        return common.enumerated().map {Word(id:$0,used:0,text:$1)}
    }
    private var background:Color {Color(uiColor:theme == .dark ? UIColor(white:31/255,alpha:1):UIColor(white:0.87,alpha:1))}
    private var capColor:Color {Color(uiColor:theme == .dark ? UIColor(white:67/255,alpha:1):.white)}
    private var activeCap:Color {Color(uiColor:theme == .dark ? UIColor(white:0.42,alpha:1):UIColor(white:0.96,alpha:1))}
    private var foreground:Color {theme == .dark ? .white : .black}
    private func size(_ n:CGFloat,_ g:BoardGeometry)->CGFloat {min(n*g.scale,n/3*1.25)}

    private func label(_ text:String,size:CGFloat, icon:String?=nil)->some View {
        Group {
            if let icon {Image(systemName:icon).font(.system(size:size,weight:.medium))}
            else {Text(text).font(.system(size:size,weight:.regular)).lineLimit(1).minimumScaleFactor(0.65)}
        }.foregroundStyle(foreground)
    }
    private func cap(_ r:KeyRect,_ g:BoardGeometry,active:Bool=false)->some View {
        RoundedRectangle(cornerRadius:min(26*g.scale,26*g.vertical))
            .fill(active ? activeCap : capColor)
            .frame(width:r.w*g.scale,height:r.h*g.vertical)
    }
    private func key(_ text:String,_ rect:KeyRect,_ g:BoardGeometry, icon:String?=nil, accessibility:String?=nil, font:CGFloat=68,active:Bool=false,_ action:@escaping ()->Void)->some View {
        let w=rect.w*g.scale,h=rect.h*g.vertical
        return Button(action:action) {
            ZStack {
                cap(rect,g,active:active)
                label(text,size:size(font,g),icon:icon)
            }.frame(width:w+min(10*g.scale,3.2),height:h+min(16*g.vertical,5.2))
                .contentShape(Rectangle())
        }.buttonStyle(KeyPressStyle()).accessibilityLabel(accessibility ?? text)
            .position(g.pos(rect))
    }
    private func letter(_ c:String,_ r:KeyRect,_ g:BoardGeometry)->some View {
        let text=board.shift && !board.symbols ? c.uppercased():c
        return key(text,r,g,accessibility:c==";" && !board.english && !board.symbols ? "分号 双拼编码":text){board.tap(c)}
    }
    private func row(_ chars:String, y:CGFloat,_ g:BoardGeometry)->some View {
        ForEach(Array(chars.enumerated()),id:\.offset){i,c in
            letter(String(c),KeyRect(x:BoardGeometry.x[i],y:y,w:92.5,h:136),g)
        }
    }
    private func third(_ chars:String,_ g:BoardGeometry)->some View {
        Group {
            if board.symbols {
                key(board.moreSymbols ? "123":"#+=",KeyRect(x:20,y:497,w:125,h:135),g,font:49){board.moreSymbols.toggle()}
            } else {
                key("⇧",KeyRect(x:20,y:497,w:125,h:135),g,icon:board.shift ? "shift.fill":"shift",accessibility:"Shift",font:65,active:board.shift){board.shift.toggle()}
            }
            ForEach(Array(chars.enumerated()),id:\.offset){i,c in
                letter(String(c),KeyRect(x:BoardGeometry.row3[i],y:497,w:92.5,h:135),g)
            }
            key("⌫",KeyRect(x:980,y:497,w:126,h:135),g,icon:"delete.left",accessibility:"退格",font:62){board.erase()}
        }
    }
    private func space(_ g:BoardGeometry)->some View {
        let r=KeyRect(x:296,y:665,w:534,h:135)
        let gesture=LongPressGesture(minimumDuration:0.55).exclusively(before:TapGesture())
        return ZStack(alignment:.bottomTrailing) {
            cap(r,g)
            Text(board.english ? "英":"双").font(.system(size:size(42,g),weight:.regular))
                .foregroundStyle(foreground.opacity(0.37)).padding(.trailing,10*g.scale).padding(.bottom,10*g.vertical)
        }.frame(width:r.w*g.scale,height:r.h*g.vertical)
            .contentShape(Rectangle())
            .gesture(gesture.onEnded {v in
                switch v {case .first:board.language();case .second:board.space()}
            })
            .accessibilityLabel("空格").accessibilityAddTraits(.isButton)
            .accessibilityAction {board.space()}
            .accessibilityAction(named:Text("中英切换")) {board.language()}
            .position(g.pos(r))
    }
    private func bottom(_ g:BoardGeometry)->some View {
        Group {
            key(board.symbols || board.emoji ? "双拼":"123",KeyRect(x:20,y:665,w:120,h:135),g,font:56){
                if board.emoji {board.toggleEmoji()} else {board.toggleSymbols()}
            }
            if showGlobe {
                // Older phone layouts ask the extension to supply a globe.
                // On full-screen iPhone the operating system draws its real footer.
                Globe(owner:board.owner).foregroundStyle(foreground)
                    .frame(width:120*g.scale,height:135*g.vertical)
                    .background(capColor,in:RoundedRectangle(cornerRadius:24*g.scale))
                    .position(g.pos(KeyRect(x:158,y:665,w:120,h:135)))
            } else {
                key("表情",KeyRect(x:158,y:665,w:120,h:135),g,icon:"face.smiling.fill",accessibility:"表情",font:65){board.toggleEmoji()}
            }
            space(g)
            key("换行",KeyRect(x:848,y:665,w:258,h:135),g,icon:"return",accessibility:"换行",font:72){board.enter()}
        }
    }

    private func wordWidth(_ w:Word,_ g:BoardGeometry)->CGFloat {
        max(139*g.scale,CGFloat(w.text.count)*size(61,g) + 42*g.scale)
    }
    private func pages(_ items:[Word],_ g:BoardGeometry)->[[Word]] {
        let width=990*g.scale
        var result:[[Word]]=[],line:[Word]=[],used:CGFloat=0
        for item in items {
            let w=min(width,wordWidth(item,g))
            if !line.isEmpty && used+w>width+0.1 {result.append(line);line=[];used=0}
            line.append(item);used+=w
        }
        if !line.isEmpty {result.append(line)}
        return result
    }
    private func select(_ w:Word) {board.choose(w);expanded=false;page=0}
    private func candidate(_ w:Word,_ g:BoardGeometry,wid:CGFloat, h:CGFloat)->some View {
        Button {select(w)} label:{
            Text(w.text).font(.system(size:size(60,g),weight:.medium)).lineLimit(1).minimumScaleFactor(0.68)
                .frame(width:wid,height:h).contentShape(Rectangle()).foregroundStyle(foreground)
        }.buttonStyle(.plain).accessibilityIdentifier("candidate-\(w.id)")
         .accessibilityLabel(w.used==0 ? "快捷词 \(w.text)" : w.text)
    }
    private func strip(_ g:BoardGeometry)->some View {
        let items=candidates
        let rows=pages(items,g)
        let idx=min(page,max(0,rows.count-1))
        let visible=rows.isEmpty ? []:rows[idx]
        let available=990*g.scale
        let raw=visible.reduce(CGFloat(0)){$0 + min(available,wordWidth($1,g))}
        let bonus=visible.isEmpty ? 0:max(0,available-raw)/CGFloat(visible.count)
        return HStack(spacing:0) {
            VStack(spacing:0) {
                if !board.keys.isEmpty {
                    Text(board.keys).font(.system(size:size(31,g),design:.monospaced))
                        .foregroundStyle(foreground.opacity(0.6)).lineLimit(1).truncationMode(.head)
                        .frame(maxWidth:.infinity,alignment:.leading).padding(.leading,30*g.scale)
                        .frame(height:35*g.vertical)
                }
                if board.failure {
                    Text("词库未加载 · 英文直输").font(.caption).foregroundStyle(.secondary).frame(maxWidth:.infinity)
                } else if board.english || board.symbols || board.emoji {
                    Text(board.emoji ? "表情":(board.symbols ? "数字与符号":"English"))
                        .font(.system(size:size(41,g))).foregroundStyle(foreground.opacity(0.55)).frame(maxWidth:.infinity)
                } else if visible.isEmpty {
                    Spacer(minLength:0)
                } else {
                    HStack(spacing:0){
                        ForEach(visible){w in
                            candidate(w,g,wid:min(available,wordWidth(w,g))+bonus,h:g.head-(board.keys.isEmpty ? 0:35*g.vertical))
                        }
                    }
                }
            }.frame(width:available,height:g.head)
                .contentShape(Rectangle())
                .gesture(DragGesture(minimumDistance:22).onEnded{v in
                    guard !expanded else{return}
                    if v.translation.width < -22 {page=min(max(0,rows.count-1),idx+1)}
                    else if v.translation.width > 22 {page=max(0,idx-1)}
                })
            Rectangle().fill(foreground.opacity(0.12))
                .frame(width:0.7,height:g.head*0.66)
            Button {
                expanded.toggle();page=0
            } label:{
                Image(systemName:expanded ? "chevron.up":"chevron.down")
                    .font(.system(size:size(56,g),weight:.regular))
                    .frame(width:134*g.scale,height:g.head).contentShape(Rectangle())
                    .foregroundStyle(foreground)
            }.buttonStyle(.plain).disabled(items.isEmpty)
                .opacity(items.isEmpty ? 0.35:1)
                .accessibilityLabel(expanded ? "收起全部候选":"展开全部候选")
        }.frame(width:1125*g.scale,height:g.head)
    }
    private func expandedList(_ g:BoardGeometry)->some View {
        let all=candidates
        let topCount=pages(all,g).first?.count ?? 0
        let rest=Array(all.dropFirst(topCount))
        return ScrollView(.vertical,showsIndicators:true) {
            CandidateFlow(maxWidth:1085*g.scale,spacing:0,rowHeight:137*g.vertical) {
                ForEach(rest){w in
                    candidate(w,g,wid:min(1085*g.scale,wordWidth(w,g)),h:137*g.vertical)
                }
            }.frame(maxWidth:.infinity,alignment:.leading)
                .padding(.horizontal,20*g.scale)
        }.frame(width:1125*g.scale,height:g.height-g.head)
          .id(board.keys)
    }
    private func emojiPad(_ g:BoardGeometry)->some View {
        ScrollView(.vertical,showsIndicators:true) {
            LazyVGrid(columns:Array(repeating:GridItem(.flexible(),spacing:0),count:6),spacing:0) {
                ForEach(emojiList,id:\.self){e in
                    Button{board.punctuation(e)}label:{
                        Text(e).font(.system(size:size(72,g))).frame(maxWidth:.infinity).frame(height:145*g.vertical).contentShape(Rectangle())
                    }.buttonStyle(.plain)
                }
            }
        }.frame(width:1125*g.scale,height:506*g.vertical)
            .position(x:562.5*g.scale,y:g.top+(159+253)*g.vertical)
    }
    var body:some View {
        GeometryReader {p in
            let g=BoardGeometry(p.size)
            ZStack(alignment:.topLeading) {
                strip(g).position(x:562.5*g.scale,y:g.top+g.head/2)
                if expanded && !candidates.isEmpty {
                    expandedList(g).position(x:562.5*g.scale,y:g.top+g.head+(g.height-g.head)/2)
                } else {
                    if board.emoji {emojiPad(g)}
                    else {
                        row(board.symbols ? (board.moreSymbols ? "[]{}#%^*+=":"1234567890"):"qwertyuiop",y:159,g)
                        row(board.symbols ? (board.moreSymbols ? "_-\\|~<>￥€@":"，。？！：；、（）「"):"asdfghjkl;",y:328,g)
                        third(board.symbols ? (board.moreSymbols ? "·…《》?!’":"＄＆＠-+/="):"zxcvbnm",g)
                    }
                    bottom(g)
                }
            }
        }.background(background,in:UnevenRoundedRectangle(topLeadingRadius:28,topTrailingRadius:28)).foregroundStyle(foreground)
            .onAppear {showGlobe=board.owner?.needsInputModeSwitchKey ?? false}
            .onChange(of:board.keys){_,_ in page=0;expanded=false}
            .onChange(of:board.emoji){_,_ in page=0;expanded=false}
            .onChange(of:board.symbols){_,_ in page=0;expanded=false}
    }
}
private struct KeyPressStyle:ButtonStyle {
    func makeBody(configuration:Configuration)->some View {
        configuration.label.opacity(configuration.isPressed ? 0.72:1)
    }
}
// Ordered flow for variable-length words; every candidate is reachable by
// scrolling, with no arbitrary page limit and no sorting by string width.
private struct CandidateFlow:Layout {
    var maxWidth:CGFloat,spacing:CGFloat,rowHeight:CGFloat
    private func plan(_ subviews:Subviews)->(points:[CGPoint],size:CGSize) {
        var points:[CGPoint]=[],x:CGFloat=0,y:CGFloat=0
        for sub in subviews {
            let w=min(maxWidth,sub.sizeThatFits(.unspecified).width)
            if x>0 && x+w>maxWidth {x=0;y+=rowHeight}
            points.append(CGPoint(x:x,y:y));x+=w+spacing
        }
        return(points,CGSize(width:maxWidth,height:subviews.isEmpty ? 0:y+rowHeight))
    }
    func sizeThatFits(proposal:ProposedViewSize,subviews:Subviews,cache:inout ())->CGSize {plan(subviews).size}
    func placeSubviews(in bounds:CGRect,proposal:ProposedViewSize,subviews:Subviews,cache:inout ()) {
        let spots=plan(subviews).points
        for (i,sub) in subviews.enumerated(){sub.place(at:CGPoint(x:bounds.minX+spots[i].x,y:bounds.minY+spots[i].y),anchor:.topLeading,proposal:.unspecified)}
    }
}
