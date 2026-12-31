#include "core.hpp"
#include "id.hpp"
#include <initguid.h>
#include <inputscope.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <atomic>
#include <functional>
#include <new>
#include <utility>

using Microsoft::WRL::ComPtr;
namespace hlwin {
HMODULE module = nullptr;
std::atomic<long> dll_refs{0};

class Edit final : public ITfEditSession {
    ULONG refs_=1;
    std::function<HRESULT(TfEditCookie)> action_;
public:
    explicit Edit(std::function<HRESULT(TfEditCookie)> action) : action_(std::move(action)) { ++dll_refs; }
    ~Edit() { --dll_refs; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out=nullptr;
        if (iid!=IID_IUnknown && iid!=__uuidof(ITfEditSession)) return E_NOINTERFACE;
        *out=static_cast<ITfEditSession*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        auto value=--refs_; if (!value) delete this; return value;
    }
    HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie cookie) override {
        try { return action_(cookie); } catch (...) { return E_FAIL; }
    }
};

class Tip final : public ITfTextInputProcessorEx, public ITfKeyEventSink,
                  public ITfThreadMgrEventSink, public ITfTextEditSink,
                  public ITfCandidateListUIElementBehavior {
    ULONG refs_=1;
    ComPtr<ITfThreadMgr> thread_;
    TfClientId client_=TF_CLIENTID_NULL;
    DWORD thread_cookie_=TF_INVALID_COOKIE, edit_cookie_=TF_INVALID_COOKIE;
    DWORD ui_id_=TF_INVALID_UIELEMENTID;
    DWORD mode_flags_=0;
    ComPtr<ITfUIElementMgr> ui_mgr_;
    ComPtr<ITfContext> context_;
    std::shared_ptr<Decoder> decoder_;
    std::string keys_;
    std::vector<Candidate> candidates_;
    UINT selection_=0;
    HWND popup_=nullptr, owner_=nullptr;
    ATOM atom_=0;
    std::wstring window_class_;
    std::wstring left_;
    RECT anchor_{};
    int row_=27, title_=31;
    bool visible_=false, host_shows_popup_=true, local_edit_=false, advising_=false;

    static bool down(int key) { return (GetKeyState(key) & 0x8000)!=0; }
    static bool modifier() {
        return down(VK_CONTROL)||down(VK_MENU)||down(VK_LWIN)||down(VK_RWIN)||down(VK_SHIFT);
    }
    static char code(WPARAM key) {
        if(key>='A' && key<='Z') return char(key-'A'+'a');
        if(key==VK_OEM_1) return ';';
        return 0;
    }
    bool key_possible(WPARAM k) const {
        if (mode_flags_ & TF_TMAE_SECUREMODE || modifier()) return false;
        if (code(k)) return true;
        if (keys_.empty()) return false;
        if(k > '0' && k <= '9') return size_t(k-'1')<candidates_.size();
        return k==VK_ESCAPE || k==VK_BACK || k==VK_SPACE || k==VK_DOWN ||
               k==VK_UP || k==VK_RETURN;
    }

    static LRESULT CALLBACK panel(HWND win, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg==WM_NCCREATE) {
            auto* cs=reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(win,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self=reinterpret_cast<Tip*>(GetWindowLongPtrW(win,GWLP_USERDATA));
        if (!self) return DefWindowProcW(win,msg,wp,lp);
        if (msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (msg==WM_LBUTTONDOWN) {
            const int y=GET_Y_LPARAM(lp)-self->title_;
            if (y>=0) self->commit_from_ui(UINT(y/self->row_));
            return 0;
        }
        if (msg==WM_PAINT) {
            PAINTSTRUCT ps{};
            HDC dc=BeginPaint(win,&ps);
            RECT bounds{};
            GetClientRect(win,&bounds);
            const bool hc=self->high_contrast();
            FillRect(dc,&bounds,GetSysColorBrush(COLOR_WINDOW));
            FrameRect(dc,&bounds,GetSysColorBrush(COLOR_3DSHADOW));
            SetBkMode(dc,TRANSPARENT);
            LOGFONTW lf{};
            lf.lfHeight=-MulDiv(15,GetDpiForWindow(win),96);
            wcscpy_s(lf.lfFaceName,L"Microsoft YaHei UI");
            HFONT font=CreateFontIndirectW(&lf);
            auto old=font?SelectObject(dc,font):nullptr;
            RECT title{12,1,bounds.right-12,self->title_};
            SetTextColor(dc,GetSysColor(COLOR_WINDOWTEXT));
            std::wstring heading(self->keys_.begin(),self->keys_.end());
            DrawTextW(dc,heading.c_str(),-1,&title,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
            for (UINT i=0;i<self->candidates_.size();++i) {
                LONG y=self->title_+self->row_*i;
                RECT line{1,y,bounds.right-1,y+self->row_};
                if (i==self->selection_) {
                    FillRect(dc,&line,GetSysColorBrush(COLOR_HIGHLIGHT));
                    SetTextColor(dc,GetSysColor(COLOR_HIGHLIGHTTEXT));
                } else SetTextColor(dc,GetSysColor(COLOR_WINDOWTEXT));
                line.left+=12; line.right-=12;
                std::wstring label=std::to_wstring(i+1)+L"   "+self->candidates_[i].text;
                if (hc) label=std::to_wstring(i+1)+L". "+self->candidates_[i].text;
                DrawTextW(dc,label.c_str(),-1,&line,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
            }
            if(old) SelectObject(dc,old);
            if(font) DeleteObject(font);
            EndPaint(win,&ps);
            return 0;
        }
        if(msg==WM_NCDESTROY && win==self->popup_) self->popup_=nullptr;
        return DefWindowProcW(win,msg,wp,lp);
    }
    bool high_contrast() const {
        HIGHCONTRASTW settings{sizeof(settings)};
        return SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(settings),&settings,0) && (settings.dwFlags&HCF_HIGHCONTRASTON);
    }
    void render() {
        if(!visible_ || !host_shows_popup_ || keys_.empty() || !owner_) return dismiss_window();
        if (!atom_) {
            window_class_=L"HLIME.Candidates."+std::to_wstring(reinterpret_cast<UINT_PTR>(this));
            WNDCLASSW cls{};
            cls.lpfnWndProc=panel;cls.hInstance=module;cls.lpszClassName=window_class_.c_str();
            cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
            atom_=RegisterClassW(&cls);
        }
        if (!atom_) return;
        if (popup_ && GetWindow(popup_,GW_OWNER)!=owner_) DestroyWindow(popup_);
        if (!popup_) popup_=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,window_class_.c_str(),
            L"HL-IME 候选",WS_POPUP,0,0,1,1,owner_,nullptr,module,this);
        if (!popup_) return;
        const int dpi=GetDpiForWindow(owner_);
        row_=MulDiv(27,dpi?dpi:96,96);
        title_=MulDiv(31,dpi?dpi:96,96);
        int width=MulDiv(410,dpi?dpi:96,96);
        int height=title_+row_*int(candidates_.size())+2;
        int x=anchor_.left, y=anchor_.bottom+4;
        HMONITOR mon=MonitorFromRect(&anchor_,MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        if(GetMonitorInfoW(mon,&mi)) {
            width=std::min(width,int(mi.rcWork.right-mi.rcWork.left));
            x=std::clamp(x,int(mi.rcWork.left),int(mi.rcWork.right-width));
            if (y+height>mi.rcWork.bottom) y=std::max(int(mi.rcWork.top),int(anchor_.top)-height-4);
        }
        BOOL first=!IsWindowVisible(popup_);
        SetWindowPos(popup_,HWND_TOP,x,y,width,height,SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_NOOWNERZORDER);
        InvalidateRect(popup_,nullptr,FALSE);
        NotifyWinEvent(first?EVENT_OBJECT_IME_SHOW:EVENT_OBJECT_IME_CHANGE,popup_,OBJID_CLIENT,CHILDID_SELF);
    }
    void dismiss_window() {
        if(popup_ && IsWindowVisible(popup_)) {
            ShowWindow(popup_,SW_HIDE);
            NotifyWinEvent(EVENT_OBJECT_IME_HIDE,popup_,OBJID_CLIENT,CHILDID_SELF);
        }
    }
    void clear() {
        keys_.clear(); candidates_.clear(); left_.clear(); selection_=0; visible_=false;
        dismiss_window();
        auto id=std::exchange(ui_id_,TF_INVALID_UIELEMENTID);
        if (id!=TF_INVALID_UIELEMENTID && ui_mgr_) ui_mgr_->EndUIElement(id);
        host_shows_popup_=true;
        owner_=nullptr;
    }
    void set_context(ITfContext* next) {
        if(context_.Get()==next) return;
        clear();
        if(context_ && edit_cookie_!=TF_INVALID_COOKIE) {
            ComPtr<ITfSource> source;
            if(SUCCEEDED(context_.As(&source))) source->UnadviseSink(edit_cookie_);
            edit_cookie_=TF_INVALID_COOKIE;
        }
        context_=next;
        if(next) {
            ComPtr<ITfSource> source;
            if(SUCCEEDED(context_.As(&source))) source->AdviseSink(__uuidof(ITfTextEditSink),
                static_cast<ITfTextEditSink*>(this),&edit_cookie_);
        }
    }
    void refresh() {
        visible_=true;
        if (ui_mgr_) {
            if(ui_id_==TF_INVALID_UIELEMENTID) {
                BOOL show=TRUE;
                if(SUCCEEDED(ui_mgr_->BeginUIElement(static_cast<ITfCandidateListUIElementBehavior*>(this),&show,&ui_id_)))
                    host_shows_popup_=!!show && !(mode_flags_ & TF_TMAE_UIELEMENTENABLEDONLY);
                else if(mode_flags_ & TF_TMAE_UIELEMENTENABLEDONLY)
                    host_shows_popup_=false;
            } else ui_mgr_->UpdateUIElement(ui_id_);
        }
        render();
    }
    static HRESULT get_selection(ITfContext* ctx,TfEditCookie cookie,ComPtr<ITfRange>& range) {
        TF_SELECTION current{};
        ULONG count=0;
        auto hr=ctx->GetSelection(cookie,TF_DEFAULT_SELECTION,1,&current,&count);
        if(FAILED(hr)) return hr;
        if(!count || !current.range) return E_FAIL;
        range.Attach(current.range);
        return S_OK;
    }
    static bool compartment_blocks(ITfContext* ctx) {
        ComPtr<ITfCompartmentMgr> mgr;
        if (FAILED(ctx->QueryInterface(IID_PPV_ARGS(&mgr)))) return false;
        for(auto id : {&GUID_COMPARTMENT_KEYBOARD_DISABLED,&GUID_COMPARTMENT_EMPTYCONTEXT}) {
            ComPtr<ITfCompartment> item;
            VARIANT value{};
            if (SUCCEEDED(mgr->GetCompartment(*id,&item)) && SUCCEEDED(item->GetValue(&value))) {
                bool block=value.vt==VT_I4 && value.lVal!=0;
                VariantClear(&value);
                if(block) return true;
            }
        }
        return false;
    }
    static bool sensitive(ITfContext* ctx,TfEditCookie cookie,ITfRange* range) {
        if (compartment_blocks(ctx)) return true;
        ComPtr<ITfContextView> view;
        HWND window=nullptr;
        if(SUCCEEDED(ctx->GetActiveView(&view))) view->GetWnd(&window);
        if(!window) window=GetFocus();
        if(window) {
            wchar_t cls[64]{};
            GetClassNameW(window,cls,64);
            if ((_wcsicmp(cls,L"Edit")==0 || _wcsnicmp(cls,L"RICHEDIT",8)==0) &&
                (GetWindowLongPtrW(window,GWL_STYLE)&ES_PASSWORD)) return true;
        }
        // Also respect input scopes supplied by non-Win32 text fields.
        ComPtr<ITfReadOnlyProperty> property;
        VARIANT value{};
        bool block=false;
        if(SUCCEEDED(ctx->GetAppProperty(GUID_PROP_INPUTSCOPE,&property)) &&
           SUCCEEDED(property->GetValue(cookie,range,&value)) &&
           value.vt==VT_UNKNOWN && value.punkVal) {
            ComPtr<ITfInputScope> scope;
            if(SUCCEEDED(value.punkVal->QueryInterface(IID_PPV_ARGS(&scope)))) {
                InputScope* values=nullptr;UINT count=0;
                if(SUCCEEDED(scope->GetInputScopes(&values,&count)) && values) {
                    for(UINT i=0;i<count;++i) {
                        if(values[i]==IS_PASSWORD || values[i]==IS_NUMERIC_PASSWORD || values[i]==IS_NUMERIC_PIN ||
                           values[i]==IS_DIGITS || values[i]==IS_NUMBER || values[i]==IS_TELEPHONE_FULLTELEPHONENUMBER) {
                            block=true;break;
                        }
                    }
                }
                CoTaskMemFree(values);
            }
        }
        VariantClear(&value);
        return block;
    }
    void caret(ITfContext* ctx,TfEditCookie cookie,ITfRange* range) {
        ComPtr<ITfContextView> view;
        owner_=nullptr;
        if(FAILED(ctx->GetActiveView(&view))) return;
        view->GetWnd(&owner_);
        if(!owner_) owner_=GetFocus();
        if(!owner_) return;
        BOOL clipped=FALSE;
        if(FAILED(view->GetTextExt(cookie,range,&anchor_,&clipped)) || IsRectEmpty(&anchor_)) {
            POINT pt{};
            if(GetCaretPos(&pt) && ClientToScreen(GetFocus(),&pt))
                anchor_={pt.x,pt.y,pt.x+1,pt.y+18};
            else
                owner_=nullptr;
        }
    }
    static std::wstring preceding(TfEditCookie cookie,ITfRange* range) {
        ComPtr<ITfRange> left;
        LONG actual=0;
        if(FAILED(range->Clone(&left)) || FAILED(left->Collapse(cookie,TF_ANCHOR_START)) ||
           FAILED(left->ShiftStart(cookie,-24,&actual,nullptr))) return {};
        WCHAR text[24]{};
        ULONG n=0;
        if(FAILED(left->GetText(cookie,0,text,24,&n))) return {};
        return std::wstring(text,n);
    }
    HRESULT insert(ITfContext* ctx,TfEditCookie cookie,const std::wstring& text) {
        ComPtr<ITfInsertAtSelection> insertion;
        auto hr=ctx->QueryInterface(IID_PPV_ARGS(&insertion));
        if(FAILED(hr)) return hr;
        local_edit_=true;
        ComPtr<ITfRange> embedded;
        hr=insertion->InsertTextAtSelection(cookie,0,text.data(),LONG(text.size()),&embedded);
        if(SUCCEEDED(hr) && embedded && SUCCEEDED(embedded->Collapse(cookie,TF_ANCHOR_END))) {
            TF_SELECTION end{embedded.Get(),{TF_AE_NONE,FALSE}};
            ctx->SetSelection(cookie,1,&end);
        }
        local_edit_=false;
        return hr;
    }
    HRESULT choose(ITfContext* ctx,TfEditCookie cookie,UINT candidate) {
        if (candidate>=candidates_.size()) return S_FALSE;
        auto chosen=candidates_[candidate];
        auto rest=chosen.used?keys_.substr(chosen.used):std::string{};
        auto hr=insert(ctx,cookie,chosen.text);
        if (FAILED(hr)) return hr;
        clear();
        if (!rest.empty()) {
            keys_=std::move(rest);
            ComPtr<ITfRange> range;
            if(SUCCEEDED(get_selection(ctx,cookie,range))) {
                left_=preceding(cookie,range.Get());
                candidates_=decoder_->query(keys_,left_);
                caret(ctx,cookie,range.Get());
                refresh();
            } else clear();
        }
        return S_OK;
    }
    HRESULT edit(ITfContext* ctx,DWORD flags,std::function<HRESULT(TfEditCookie)> action) {
        if (!ctx || client_==TF_CLIENTID_NULL) return E_UNEXPECTED;
        ComPtr<ITfEditSession> session;
        session.Attach(new Edit(std::move(action)));
        HRESULT outcome=E_FAIL;
        HRESULT hr=ctx->RequestEditSession(client_,session.Get(),flags,&outcome);
        return FAILED(hr)?hr:outcome;
    }
    void commit_from_ui(UINT candidate) noexcept {
        try {
            ComPtr<ITfContext> ctx=context_;
            if(!ctx) return;
            edit(ctx.Get(),TF_ES_SYNC|TF_ES_READWRITE,[&](TfEditCookie cookie) {
                ComPtr<ITfRange> range;
                if(FAILED(get_selection(ctx.Get(),cookie,range)) || sensitive(ctx.Get(),cookie,range.Get())) {
                    clear(); return S_FALSE;
                }
                return choose(ctx.Get(),cookie,candidate);
            });
        } catch(...) { clear(); }
    }
    HRESULT on_key(ITfContext* ctx,WPARAM k,TfEditCookie cookie) {
        ComPtr<ITfRange> range;
        HRESULT hr=get_selection(ctx,cookie,range);
        if(FAILED(hr) || sensitive(ctx,cookie,range.Get())) {clear();return S_FALSE;}
        if(k==VK_ESCAPE) {clear();return S_OK;}
        if(k==VK_SPACE || (k>'0'&&k<='9')) {
            if(!candidates_.empty()) return choose(ctx,cookie,k==VK_SPACE?selection_:UINT(k-'1'));
            auto raw=std::wstring(keys_.begin(),keys_.end());
            if(k==VK_SPACE) raw+=L' ';
            hr=insert(ctx,cookie,raw);
            if (SUCCEEDED(hr)) clear();
            return hr;
        }
        if(k==VK_RETURN) {
            auto raw=std::wstring(keys_.begin(),keys_.end());
            hr=insert(ctx,cookie,raw);
            if(SUCCEEDED(hr)) clear();
            return hr;
        }
        if(k==VK_UP || k==VK_DOWN) {
            if(!candidates_.empty()) {
                auto count=UINT(candidates_.size());
                selection_=(selection_+count+(k==VK_UP?-1:1))%count;
                refresh();
            }
            return S_OK;
        }
        if(k==VK_BACK) {
            if(!keys_.empty()) keys_.pop_back();
            if(keys_.empty()) {clear();return S_OK;}
        } else {
            if(keys_.size()>=64) return S_FALSE;
            if(!decoder_) decoder_=decoder_for(module);
            keys_.push_back(code(k));
        }
        left_=preceding(cookie,range.Get());
        candidates_=decoder_->query(keys_,left_);
        selection_=0;
        caret(ctx,cookie,range.Get());
        refresh();
        return S_OK;
    }

public:
    Tip() {++dll_refs;}
    ~Tip() {
        if(popup_) DestroyWindow(popup_);
        if(atom_) UnregisterClassW(window_class_.c_str(),module);
        --dll_refs;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out) return E_POINTER;
        *out=nullptr;
        if(id==IID_IUnknown || id==__uuidof(ITfTextInputProcessor) || id==__uuidof(ITfTextInputProcessorEx))
            *out=static_cast<ITfTextInputProcessorEx*>(this);
        else if(id==__uuidof(ITfKeyEventSink)) *out=static_cast<ITfKeyEventSink*>(this);
        else if(id==__uuidof(ITfThreadMgrEventSink)) *out=static_cast<ITfThreadMgrEventSink*>(this);
        else if(id==__uuidof(ITfTextEditSink)) *out=static_cast<ITfTextEditSink*>(this);
        else if(id==__uuidof(ITfUIElement) || id==__uuidof(ITfCandidateListUIElement) ||
                id==__uuidof(ITfCandidateListUIElementBehavior))
            *out=static_cast<ITfCandidateListUIElementBehavior*>(this);
        else return E_NOINTERFACE;
        AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++refs_;}
    ULONG STDMETHODCALLTYPE Release() override {auto n=--refs_;if(!n) delete this;return n;}
    HRESULT STDMETHODCALLTYPE Activate(ITfThreadMgr* thread,TfClientId client) override {return ActivateEx(thread,client,0);}
    HRESULT STDMETHODCALLTYPE ActivateEx(ITfThreadMgr* thread,TfClientId client,DWORD flags) override {
        return activate_thread(thread,client,flags,true);
    }
    HRESULT activate_thread(ITfThreadMgr* thread,TfClientId client,DWORD flags,bool subscribe_keys) {
        if(!thread || client==TF_CLIENTID_NULL) return E_INVALIDARG;
        if(flags & TF_TMAE_SECUREMODE) return E_ACCESSDENIED;
        thread_=thread;client_=client;mode_flags_=flags;
        if(subscribe_keys) {
            ComPtr<ITfKeystrokeMgr> keys;
            auto hr=thread_.As(&keys);
            if(SUCCEEDED(hr)) hr=keys->AdviseKeyEventSink(client_,static_cast<ITfKeyEventSink*>(this),TRUE);
            if(FAILED(hr)) {thread_.Reset();client_=TF_CLIENTID_NULL;return hr;}
            advising_=true;
        }
        ComPtr<ITfSource> source;
        if(SUCCEEDED(thread_.As(&source))) source->AdviseSink(__uuidof(ITfThreadMgrEventSink),
            static_cast<ITfThreadMgrEventSink*>(this),&thread_cookie_);
        thread_.As(&ui_mgr_);
        ComPtr<ITfDocumentMgr> focused;
        if(SUCCEEDED(thread->GetFocus(&focused))) OnSetFocus(focused.Get(),nullptr);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Deactivate() override {
        set_context(nullptr);
        clear();
        if(thread_) {
            ComPtr<ITfKeystrokeMgr> keys;
            if(advising_ && SUCCEEDED(thread_.As(&keys))) keys->UnadviseKeyEventSink(client_);
            ComPtr<ITfSource> source;
            if(thread_cookie_!=TF_INVALID_COOKIE && SUCCEEDED(thread_.As(&source))) source->UnadviseSink(thread_cookie_);
        }
        thread_cookie_=TF_INVALID_COOKIE;
        client_=TF_CLIENTID_NULL;advising_=false;
        ui_mgr_.Reset();thread_.Reset();decoder_.reset();
        if(popup_) DestroyWindow(popup_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnSetFocus(BOOL focused) override {
        if(!focused) clear();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnTestKeyDown(ITfContext* c,WPARAM k,LPARAM,BOOL* eaten) override {
        if(!eaten) return E_POINTER;
        *eaten=c && key_possible(k) && !compartment_blocks(c);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnTestKeyUp(ITfContext*,WPARAM,LPARAM,BOOL* eaten) override {
        if(!eaten) return E_POINTER;
        *eaten=FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnKeyDown(ITfContext* ctx,WPARAM k,LPARAM,BOOL* eaten) override {
        if(!eaten) return E_POINTER;
        *eaten=FALSE;
        try {
            if(!ctx) return S_OK;
            if(ctx!=context_.Get()) set_context(ctx);
            if(!key_possible(k)) return S_OK;
            auto hr=edit(ctx,TF_ES_SYNC|TF_ES_READWRITE,[&](TfEditCookie cookie){return on_key(ctx,k,cookie);});
            *eaten=hr==S_OK;
            if(FAILED(hr)) clear();
        } catch(...) {clear();}
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnKeyUp(ITfContext*,WPARAM,LPARAM,BOOL* eaten) override {
        return OnTestKeyUp(nullptr,0,0,eaten);
    }
    HRESULT STDMETHODCALLTYPE OnPreservedKey(ITfContext*,REFGUID,BOOL* eaten) override {
        return OnTestKeyUp(nullptr,0,0,eaten);
    }
    HRESULT STDMETHODCALLTYPE OnInitDocumentMgr(ITfDocumentMgr*) override {return S_OK;}
    HRESULT STDMETHODCALLTYPE OnUninitDocumentMgr(ITfDocumentMgr*) override {return S_OK;}
    HRESULT STDMETHODCALLTYPE OnSetFocus(ITfDocumentMgr* next,ITfDocumentMgr*) override {
        ComPtr<ITfContext> top;
        if(next) next->GetTop(&top);
        set_context(top.Get());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPushContext(ITfContext* ctx) override {
        ComPtr<ITfDocumentMgr> doc,focused;
        if(ctx && thread_ && SUCCEEDED(ctx->GetDocumentMgr(&doc)) &&
           SUCCEEDED(thread_->GetFocus(&focused)) && doc.Get()==focused.Get()) set_context(ctx);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPopContext(ITfContext* ctx) override {
        if(ctx==context_.Get()) set_context(nullptr);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnEndEdit(ITfContext*,TfEditCookie,ITfEditRecord* record) override {
        BOOL changed=FALSE;
        if(!local_edit_ && !keys_.empty() && record &&
           SUCCEEDED(record->GetSelectionStatus(&changed)) && changed) clear();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetDescription(BSTR* out) override {
        if(!out) return E_POINTER;
        *out=SysAllocString(name);return *out?S_OK:E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE GetGUID(GUID* out) override {if(!out)return E_POINTER;*out=candidates_id;return S_OK;}
    HRESULT STDMETHODCALLTYPE Show(BOOL show) override {
        visible_=!!show;
        try {render();} catch(...) {return E_FAIL;}
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE IsShown(BOOL* shown) override {if(!shown)return E_POINTER;*shown=visible_;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetUpdatedFlags(DWORD* flags) override {
        if(!flags)return E_POINTER;
        *flags=TF_CLUIE_DOCUMENTMGR|TF_CLUIE_COUNT|TF_CLUIE_SELECTION|TF_CLUIE_STRING|TF_CLUIE_PAGEINDEX|TF_CLUIE_CURRENTPAGE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDocumentMgr(ITfDocumentMgr** doc) override {
        if(!doc)return E_POINTER;
        *doc=nullptr;return context_?context_->GetDocumentMgr(doc):E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE GetCount(UINT* count) override {if(!count)return E_POINTER;*count=UINT(candidates_.size());return S_OK;}
    HRESULT STDMETHODCALLTYPE GetSelection(UINT* out) override {if(!out)return E_POINTER;*out=selection_;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetString(UINT index,BSTR* out) override {
        if(!out)return E_POINTER;
        *out=nullptr;
        if(index>=candidates_.size())return E_INVALIDARG;
        *out=SysAllocString(candidates_[index].text.c_str());return *out?S_OK:E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE GetPageIndex(UINT* indexes,UINT capacity,UINT* pages) override {
        if(!pages)return E_POINTER;
        *pages=candidates_.empty()?0:1;
        if(indexes&&capacity&&*pages)indexes[0]=0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetPageIndex(UINT* index,UINT count) override {
        return count==0 || (count==1 && index && index[0]==0)?S_OK:E_INVALIDARG;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentPage(UINT* out) override {if(!out)return E_POINTER;*out=0;return S_OK;}
    HRESULT STDMETHODCALLTYPE SetSelection(UINT n) override {
        if(n>=candidates_.size())return E_INVALIDARG;
        selection_=n;
        try {render();} catch(...) {return E_FAIL;}
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Finalize() override {commit_from_ui(selection_);return S_OK;}
    HRESULT STDMETHODCALLTYPE Abort() override {clear();return S_OK;}
};

// Not exported by the DLL. A TIP not selected by Windows cannot install a
// foreground keystroke sink; test the same logic with a private TSF context.
HRESULT bind_for_test(ITfThreadMgr* thread,TfClientId client,ITfTextInputProcessorEx** out) {
    auto tip = new(std::nothrow) Tip;
    if(!tip)return E_OUTOFMEMORY;
    auto hr=tip->activate_thread(thread,client,TF_TMAE_UIELEMENTENABLEDONLY,false);
    if(FAILED(hr)) {tip->Release();return hr;}
    *out=tip;
    return S_OK;
}

class Factory final : public IClassFactory {
    std::atomic<ULONG> refs_{1};
public:
    Factory(){++dll_refs;}
    ~Factory(){--dll_refs;}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        *out=nullptr;
        if(id!=IID_IUnknown && id!=IID_IClassFactory)return E_NOINTERFACE;
        *out=this;AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++refs_;}
    ULONG STDMETHODCALLTYPE Release() override {auto v=--refs_;if(!v)delete this;return v;}
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer,REFIID id,void** out) override {
        if(!out)return E_POINTER;
        *out=nullptr;
        if(outer)return CLASS_E_NOAGGREGATION;
        auto* tip=new(std::nothrow)Tip;
        if(!tip)return E_OUTOFMEMORY;
        auto hr=tip->QueryInterface(id,out);tip->Release();return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {if(lock)++dll_refs;else --dll_refs;return S_OK;}
};
} // namespace hlwin

BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH) hlwin::module=instance;
    return TRUE;
}
extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID cls,REFIID iface,void** out) {
    if(!out)return E_POINTER;
    *out=nullptr;
    if(cls!=hlwin::tip_id)return CLASS_E_CLASSNOTAVAILABLE;
    auto* f=new(std::nothrow)hlwin::Factory;
    if(!f)return E_OUTOFMEMORY;
    auto hr=f->QueryInterface(iface,out);f->Release();return hr;
}
extern "C" HRESULT WINAPI DllCanUnloadNow() {return hlwin::dll_refs.load()?S_FALSE:S_OK;}
