// Native Fcitx5 frontend. The model and decoder stay shared with the IBus build.
#include "words.hpp"
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/surroundingtext.h>
#include <charconv>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string_view>
#include <utility>

namespace {
using namespace fcitx;
constexpr int PageSize=9, MaxWidth=92, CandidateOverhead=5;
constexpr char Name[]="hl-mspy";
int width(const std::string &text) {
    int n=0;
    for (const char *p=text.c_str();*p;p=g_utf8_next_char(p)) {
        gunichar c=g_utf8_get_char(p);
        auto t=g_unichar_type(c);
        if (t!=G_UNICODE_NON_SPACING_MARK && t!=G_UNICODE_ENCLOSING_MARK &&
            t!=G_UNICODE_SPACING_MARK && t!=G_UNICODE_FORMAT) n+=g_unichar_iswide(c)?2:1;
    }
    return n;
}
std::string display(const Choice &c) {
    switch (c.kind) {
    case 2: return c.text+"  〔纠〕";
    case 4: return c.text+" ▸";
    case 5: return c.text+"  〔个人〕";
    default: return c.text;
    }
}
size_t count(const std::string &text) { return g_utf8_strlen(text.c_str(),text.size()); }

class Engine;
class Word final : public CandidateWord {
    Engine &engine_;
    size_t generation_;
    int index_;
public:
    Word(Engine &engine,size_t generation,int index,const std::string &text):
        CandidateWord(Text(text)),engine_(engine),generation_(generation),index_(index) {}
    void select(InputContext *ic) const override;
};
class List final : public CommonCandidateList {
    std::vector<int> widths_;
public:
    void appendWord(Engine &engine,size_t generation,const Choice &c) {
        auto text=display(c);
        int i=widths_.size();
        widths_.push_back(width(text)+CandidateOverhead);
        append<Word>(engine,generation,i,text);
    }
    void layout() {
        int n=0;
        for (int i=currentPage()*PageSize; i<(currentPage()+1)*PageSize && i<int(widths_.size()); ++i)
            n+=widths_[i];
        setLayoutHint(n>MaxWidth?CandidateLayoutHint::Vertical:CandidateLayoutHint::Horizontal);
    }
    void prev() override {CommonCandidateList::prev();layout();}
    void next() override {CommonCandidateList::next();layout();}
    void setPage(int page) override {CommonCandidateList::setPage(page);layout();}
};

struct State final : InputContextProperty {
    struct Part {std::string code,text;};
    std::string keys,left,hint;
    size_t cursor=0,generation=0;
    bool ascii=false,undo=false,numeric=false,quote=false,apostrophe=false;
    KeySym shift=FcitxKey_None;
    std::vector<Part> parts;
    std::vector<Choice> items;
    std::unique_ptr<List> pending;
    List *list=nullptr;
    std::string fixed() const {
        std::string s;
        for (const auto &p:parts) s+=p.text;
        return s;
    }
    void clear(bool all=false) {
        keys.clear();cursor=0;parts.clear();items.clear();hint.clear();pending.reset();list=nullptr;
        ++generation;undo=false;shift=FcitxKey_None;
        if (all) {left.clear();numeric=quote=apostrophe=false;}
    }
};
bool secret(const InputContext *ic) {return ic->capabilityFlags().testAny(CapabilityFlag::PasswordOrSensitive);}
const std::map<KeySym,std::string> punctuation={
    {FcitxKey_comma,"，"},{FcitxKey_period,"。"},{FcitxKey_slash,"、"},
    {FcitxKey_question,"？"},{FcitxKey_semicolon,"；"},{FcitxKey_colon,"："},
    {FcitxKey_exclam,"！"},{FcitxKey_parenleft,"（"},{FcitxKey_parenright,"）"},
    {FcitxKey_less,"《"},{FcitxKey_greater,"》"},{FcitxKey_bracketleft,"【"},
    {FcitxKey_bracketright,"】"},{FcitxKey_backslash,"、"},{FcitxKey_asciitilde,"～"},
    {FcitxKey_asciicircum,"……"},{FcitxKey_dollar,"￥"}
};

class Engine final : public InputMethodEngineV2 {
    SimpleInputContextPropertyFactory<State> factory_;
    std::unique_ptr<Handle,decltype(&hl_destroy)> decoder_{nullptr,hl_destroy};
    std::unique_ptr<Words> words_;
    std::unique_ptr<HandlerTableEntry<EventHandler>> capability_;
    bool tried_=false;
    State &state(InputContext *ic) {return *ic->propertyFor(&factory_);}
    bool load() {
        if (tried_) return bool(decoder_);
        tried_=true;
        const auto *overrideDir=std::getenv("HL_MODEL_DIR");
        std::filesystem::path path=overrideDir && *overrideDir ? overrideDir : HL_MODEL_DIR;
        auto base=path/"base.hlm",assoc=path/"skip.hla",rank=path/"long.hlr",
             shortRank=path/"short.hlr",classes=path/"class.hlc";
        decoder_.reset(hl_create(base.c_str(),assoc.c_str(),rank.c_str(),shortRank.c_str(),classes.c_str(),2));
        if (!decoder_) {FCITX_ERROR() << "HL-IME model initialization failed: " << hl_error();return false;}
        words_=std::make_unique<Words>(decoder_.get());
        return true;
    }
    void show(InputContext *ic,const std::string &commit={}) {
        auto &s=state(ic);
        auto &p=ic->inputPanel();
        p.setPreedit(Text{});
        p.setClientPreedit(Text{});
        p.setAuxDown(Text{});
        if (!s.keys.empty()) {
            Text pre;
            auto fixed=s.fixed();
            pre.append(fixed+s.keys,TextFormatFlag::Underline);
            pre.setCursor(int(fixed.size()+s.cursor));
            if (ic->capabilityFlags().test(CapabilityFlag::Preedit) && ic->isPreeditEnabled())
                p.setClientPreedit(pre);
            else p.setPreedit(pre);
            std::string aux;
            if (!s.hint.empty()) aux="Tab  "+s.hint;
            if (s.list) {
                const auto a=s.items.begin()+s.list->currentPage()*PageSize;
                const auto b=a+s.list->size();
                for (const auto &[kind,label]:{std::pair{1,"未完成音节"},std::pair{4,"▸ 分段"}})
                    if (std::any_of(a,b,[&](const auto &c){return c.kind==kind;}))
                        aux+=(aux.empty()?"":"  ")+std::string(label);
            }
            if (!aux.empty()) p.setAuxDown(Text(aux));
        }
        if (s.pending) p.setCandidateList(std::move(s.pending));
        else if (!s.list) p.setCandidateList(nullptr);
        ic->updatePreedit();
        ic->updateUserInterface(UserInterfaceComponent::InputPanel);
        if (!commit.empty() && !secret(ic)) ic->commitString(commit);
    }
    void refresh(State &s) {
        s.items.clear();s.hint.clear();s.pending.reset();s.list=nullptr;++s.generation;
        if (s.keys.empty()) return;
        const auto code=s.cursor?s.keys.substr(0,s.cursor):s.keys;
        const size_t limit=code.size()==2?1024:45;
        const auto left=tail(s.left+s.fixed());
        const char *r=hl_query(decoder_.get(),code.c_str(),left.c_str(),limit,1);
        if (!r) return;
        std::istringstream in(r);
        std::getline(in,s.hint);
        for (std::string row;std::getline(in,row);) {
            auto a=row.find('\t'),b=a==std::string::npos?a:row.find('\t',a+1);
            if (b==std::string::npos || b+1==row.size()) continue;
            size_t used=0; int kind=0;
            auto parseUsed=std::from_chars(row.data(),row.data()+a,used);
            auto parseKind=std::from_chars(row.data()+a+1,row.data()+b,kind);
            if (parseUsed.ec!=std::errc{} || parseUsed.ptr!=row.data()+a ||
                parseKind.ec!=std::errc{} || parseKind.ptr!=row.data()+b || !used || used>code.size()) continue;
            s.items.push_back({row.substr(b+1),used,kind});
        }
        words_->supplement(code,s.items,s.hint,limit);
        if (code.size()!=s.keys.size()) s.hint.clear();
        if (s.items.empty()) return;
        s.pending=std::make_unique<List>();
        s.list=s.pending.get();
        s.list->setPageSize(PageSize);
        KeyList nums;
        for (int i=0;i<PageSize;++i) nums.emplace_back(static_cast<KeySym>(FcitxKey_1+i));
        s.list->setSelectionKey(nums);
        s.list->setCursorPositionAfterPaging(CursorPositionAfterPaging::ResetToFirst);
        for (const auto &c:s.items) s.list->appendWord(*this,s.generation,c);
        s.list->setGlobalCursorIndex(0);
        s.list->layout();
    }
    static std::string finish(State &s,std::string value) {
        s.left=tail(s.left+value); s.numeric=!value.empty() && value.back()>='0' && value.back()<='9';
        s.clear();
        return value;
    }
    std::string select(State &s,int i) {
        if (i<0 || i>=int(s.items.size()) || s.keys.empty()) return {};
        const auto c=s.items[i];
        if (!c.used || c.used>s.keys.size()) return {};
        const auto code=s.keys.substr(0,c.used);
        const bool remember=(c.kind==0 || c.kind==4 || c.kind==5) &&
             c.used==2*count(c.text) && (i!=0 || !s.parts.empty());
        s.parts.push_back({code,c.text});
        s.keys.erase(0,c.used);
        s.cursor=s.keys.size();
        if (!s.keys.empty()) {refresh(s);s.undo=true;return {};}
        auto value=s.fixed();
        if (s.parts.size()>1 && std::all_of(s.parts.begin(),s.parts.end(),[](const auto &p){
                     return p.code.size()==2*count(p.text);})) {
            std::string combined;
            for (const auto &p:s.parts) combined+=p.code;
            words_->edit(combined,value);
        } else if (remember) words_->edit(code,c.text);
        return finish(s,std::move(value));
    }
    std::string complete(State &s) {
        if (s.keys.empty()) return {};
        if (s.cursor!=s.keys.size()) {s.cursor=s.keys.size();refresh(s);}
        if (s.list) {
            int i=s.list->globalCursorIndex();
            if (i>=0 && s.items[i].used==s.keys.size()) return select(s,i);
            if (s.items[0].used==s.keys.size()) return select(s,0);
        }
        return finish(s,s.fixed()+s.keys);
    }
    void refreshLeft(InputContext *ic,State &s) {
        if (!ic->capabilityFlags().test(CapabilityFlag::SurroundingText)) return;
        const auto &around=ic->surroundingText();
        if (!around.isValid() || !g_utf8_validate(around.text().data(),around.text().size(),nullptr)) return;
        const auto cursor=std::min(around.cursor(),around.anchor());
        const auto *start=around.text().c_str(), *end=g_utf8_offset_to_pointer(start,cursor);
        s.left=tail(std::string(start,end));
        s.numeric=end!=start && end[-1]>='0' && end[-1]<='9';
    }
public:
    explicit Engine(Instance *instance) {
        instance->inputContextManager().registerProperty("hlmspy",&factory_);
        capability_=instance->watchEvent(EventType::InputContextCapabilityChanged,EventWatcherPhase::Default,
            [this,instance](Event &event) {
                auto *ic=static_cast<InputContextEvent &>(event).inputContext();
                if (instance->inputMethod(ic)==Name && secret(ic)) {state(ic).clear(true);show(ic);}
            });
    }
    void reset(const InputMethodEntry &,InputContextEvent &e) override {
        auto *ic=e.inputContext();
        state(ic).clear(true);
        if (decoder_) hl_reset(decoder_.get());
        show(ic);
    }
    std::string subModeLabelImpl(const InputMethodEntry &,InputContext &ic) override {
        return state(&ic).ascii?"英":"中";
    }
    void click(InputContext *ic,size_t generation,int i) {
        if (secret(ic)) return;
        auto &s=state(ic);
        if (generation==s.generation) show(ic,select(s,i));
    }
    void keyEvent(const InputMethodEntry &,KeyEvent &e) override {
        auto *ic=e.inputContext();
        auto &s=state(ic);
        if (secret(ic)) {
            if (!s.keys.empty() || !s.left.empty()) {s.clear(true);show(ic);}
            return;
        }
        auto k=e.key().sym();
        const auto mods=e.key().states();
        const bool shift=mods.test(KeyState::Shift);
        const bool control=mods.test(KeyState::Ctrl);
        const bool other=(mods.test(KeyState::Alt) || mods.test(KeyState::Super) || mods.test(KeyState::Hyper) || mods.test(KeyState::Meta));
        const auto handle=[&](const std::string &value={}){e.filterAndAccept();show(ic,value);};
        if (k==FcitxKey_Shift_L || k==FcitxKey_Shift_R) {
            if (!e.isRelease()) s.shift=(control||other)?FcitxKey_None:k;
            else {
                auto previous=std::exchange(s.shift,FcitxKey_None);
                if (previous==k) {
                    std::string raw=s.fixed()+s.keys;
                    s.ascii=!s.ascii;s.clear(true);
                    handle(raw);
                }
            }
            return;
        }
        if (e.isRelease()) return;
        s.shift=FcitxKey_None;
        if (control && !shift && !other && k==FcitxKey_Delete && s.list) {
            int i=s.list->globalCursorIndex();
            if (i>=0 && s.items[i].kind==5) {
                words_->edit(s.keys.substr(0,s.items[i].used),s.items[i].text,true);
                refresh(s);
            }
            handle();return;
        }
        if (control || other) {
            if (!s.keys.empty()) {s.clear(true);show(ic);}
            return;
        }
        if (s.ascii || mods.test(KeyState::CapsLock)) return;
        if (k==FcitxKey_Escape && !s.keys.empty()) {s.clear();handle();return;}
        if (k==FcitxKey_BackSpace) {
            if (s.keys.empty()) {
                if (!s.left.empty()) s.left.erase(g_utf8_find_prev_char(s.left.c_str(),s.left.c_str()+s.left.size())-s.left.c_str());
                return;
            }
            if (!s.parts.empty() && (s.undo || !s.cursor || s.keys.size()==1)) {
                auto code=std::move(s.parts.back().code);s.parts.pop_back();
                s.keys=code+s.keys;s.cursor=code.size();s.undo=!s.parts.empty();
            } else if (s.cursor) s.keys.erase(--s.cursor,1);
            refresh(s);handle();return;
        }
        if (s.keys.empty()) refreshLeft(ic,s);
        if (!s.keys.empty()) {
            if (k==FcitxKey_Left || k==FcitxKey_Right || k==FcitxKey_Home || k==FcitxKey_End || k==FcitxKey_Delete) {
                s.undo=false;
                if (k==FcitxKey_Home) s.cursor=0;
                if (k==FcitxKey_End) s.cursor=s.keys.size();
                if (k==FcitxKey_Left && s.cursor) --s.cursor;
                if (k==FcitxKey_Right && s.cursor<s.keys.size()) ++s.cursor;
                if (k==FcitxKey_Delete && s.cursor<s.keys.size()) {
                    s.keys.erase(s.cursor,1);
                    if (s.keys.empty() && !s.parts.empty()) {
                        s.keys=std::move(s.parts.back().code);s.parts.pop_back();s.cursor=s.keys.size();
                    }
                }
                refresh(s);handle();return;
            }
            if (k==FcitxKey_Return || k==FcitxKey_KP_Enter) {handle(finish(s,s.fixed()+s.keys));return;}
            if (k==FcitxKey_space || (k==FcitxKey_Tab && !s.hint.empty())) {
                if (k==FcitxKey_Tab) handle(finish(s,s.fixed()+s.hint));
                else if (!s.list) handle(finish(s,s.fixed()+s.keys));
                else handle(select(s,std::max(0,s.list->globalCursorIndex())));
                return;
            }
            if (k>=FcitxKey_1 && k<=FcitxKey_9) {
                if (s.list) handle(select(s,s.list->currentPage()*PageSize+k-FcitxKey_1)); else handle();
                return;
            }
            if (k==FcitxKey_Up || k==FcitxKey_Down || k==FcitxKey_Tab ||
                k==FcitxKey_Page_Up || k==FcitxKey_Page_Down || k==FcitxKey_minus || k==FcitxKey_equal) {
                if (s.list) {
                    bool prev=k==FcitxKey_Page_Up || k==FcitxKey_minus;
                    if (prev || k==FcitxKey_Page_Down || k==FcitxKey_equal) {
                        int n=s.list->totalPages();
                        int p=(s.list->currentPage()+n+(prev?-1:1))%n;
                        s.list->setPage(p);
                        s.list->setGlobalCursorIndex(p*PageSize);
                    } else {
                        int n=s.items.size(), i=std::max(0,s.list->globalCursorIndex());
                        i=(i+n+(k==FcitxKey_Up?-1:1))%n;
                        s.list->setPage(i/PageSize);
                        s.list->setGlobalCursorIndex(i);
                    }
                    s.list->layout();
                }
                handle();return;
            }
        }
        const bool isLetter=k>=FcitxKey_a && k<=FcitxKey_z && !shift;
        bool semicolon=k==FcitxKey_semicolon && s.cursor%2 && decoder_ &&
            hl_normalize(decoder_.get(),(s.keys.substr(s.cursor-1,1)+";").c_str());
        if (isLetter || semicolon) {
            if (!load()) return;
            size_t len=s.keys.size(); for (const auto &p:s.parts) len+=p.code.size();
            if (len<128) {s.keys.insert(s.cursor++,1,char(k));s.undo=false;refresh(s);}
            handle();return;
        }
        if (auto p=punctuation.find(k);p!=punctuation.end() || k==FcitxKey_quotedbl || k==FcitxKey_apostrophe) {
            if (s.numeric && s.keys.empty() && k==FcitxKey_period) {s.numeric=false;return;}
            auto text=complete(s);
            if (p!=punctuation.end()) text+=p->second;
            else if (k==FcitxKey_quotedbl) {text+=s.quote?"”":"“";s.quote=!s.quote;}
            else {text+=s.apostrophe?"’":"‘";s.apostrophe=!s.apostrophe;}
            s.left.clear();s.numeric=false;handle(text);return;
        }
        if (k>=33 && k<=126 && !s.keys.empty()) {
            handle(finish(s,s.fixed()+s.keys+char(k)));return;
        }
        if (s.keys.empty()) {s.left.clear();s.numeric=k>=FcitxKey_0 && k<=FcitxKey_9;}
    }
};
void Word::select(InputContext *ic) const {
    auto &engine=engine_;
    const auto generation=generation_;
    const auto index=index_;
    engine.click(ic,generation,index);
}
class Factory final : public AddonFactory {
    AddonInstance *create(AddonManager *manager) override {return new Engine(manager->instance());}
};
}
FCITX_ADDON_FACTORY(Factory);
