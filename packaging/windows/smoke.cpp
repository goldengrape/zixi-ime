#include "core.hpp"
#include "id.hpp"
#include "test_store.hpp"
#include <iostream>
#include <cwchar>

using Microsoft::WRL::ComPtr;
namespace hlwin { HRESULT bind_for_test(ITfThreadMgr*,TfClientId,ITfTextInputProcessorEx**); }

static void expect(bool pass,const char* step) {
    if(!pass)throw std::runtime_error(step);
}
static void ok(HRESULT hr,const char* step) {
    if(FAILED(hr)) {
        std::cerr<<step<<" 0x"<<std::hex<<unsigned(hr)<<std::dec<<"\n";
        throw std::runtime_error(step);
    }
}
struct Unload {
    HMODULE dll;
    ~Unload(){if(dll)FreeLibrary(dll);}
};

static void tsf_test(const std::filesystem::path& dll) {
    // No calls to DllRegisterServer. This real TSF document belongs to this
    // executable only, and uses a private memory-backed text store.
    Unload module{LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32)};
    if(!module.dll) {
        std::cerr<<"Cannot load TSF DLL "<<GetLastError()<<"\n";
        throw std::runtime_error("LoadLibraryEx failed");
    }
    using GetFactory=HRESULT(WINAPI*)(REFCLSID,REFIID,void**);
    using CanUnload=HRESULT(WINAPI*)();
    auto fn=reinterpret_cast<GetFactory>(GetProcAddress(module.dll,"DllGetClassObject"));
    auto can=reinterpret_cast<CanUnload>(GetProcAddress(module.dll,"DllCanUnloadNow"));
    expect(fn && can && GetProcAddress(module.dll,"DllRegisterServer") &&
           GetProcAddress(module.dll,"DllUnregisterServer"),"check DLL exports");
    ComPtr<IClassFactory> factory;
    ok(fn(hlwin::tip_id,IID_PPV_ARGS(&factory)),"DllGetClassObject");
    ComPtr<ITfTextInputProcessorEx> tip;
    ok(factory->CreateInstance(nullptr,IID_PPV_ARGS(&tip)),"CreateInstance");
    ComPtr<ITfKeyEventSink> keys;
    ComPtr<ITfCandidateListUIElementBehavior> ui;
    ok(tip.As(&keys),"get key sink");
    ok(tip.As(&ui),"get UI element behavior");
    ui.Reset();keys.Reset();tip.Reset();factory.Reset();
    expect(can()==S_OK,"check COM lifetime");
    ComPtr<ITfThreadMgrEx> thread;
    ok(CoCreateInstance(CLSID_TF_ThreadMgr,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&thread)),"create TSF thread manager");
    TfClientId id=0;
    ok(thread->ActivateEx(&id,TF_TMAE_NOACTIVATETIP|TF_TMAE_UIELEMENTENABLEDONLY),"activate TSF thread manager");
    ComPtr<ITfDocumentMgr> doc;
    ok(thread->CreateDocumentMgr(&doc),"create TSF document");
    ComPtr<TestStore> store;
    store.Attach(new TestStore);
    ComPtr<ITfContext> ctx;
    TfEditCookie cookie=0;
    ok(doc->CreateContext(id,0,static_cast<ITextStoreACP*>(store.Get()),&ctx,&cookie),"create TSF context");
    ok(doc->Push(ctx.Get()),"push context");
    ok(thread->SetFocus(doc.Get()),"focus TSF document");
    ok(hlwin::bind_for_test(thread.Get(),id,&tip),"bind TIP implementation to private TSF context");
    ok(tip.As(&keys),"test key sink");
    ok(tip.As(&ui),"test UI element behavior");
    try {
        auto press=[&](WPARAM key,bool should_eat) {
            BOOL eaten=FALSE;
            ok(keys->OnKeyDown(ctx.Get(),key,0,&eaten),"key handler");
            if(!!eaten!=should_eat) {std::cerr<<"Unexpected key routing: "<<key<<"\n";throw std::runtime_error("unexpected key routing");}
        };
        auto type=[&](std::string_view v){for(unsigned char k:v)press(k,true);};
        type("NIHK");
        UINT count=0;
        ok(ui->GetCount(&count),"get candidate count");
        expect(count>=1,"empty TSF candidate list");
        BSTR first=nullptr;
        ok(ui->GetString(0,&first),"get candidate string");
        bool first_matches=first&&std::wstring_view(first,SysStringLen(first))==L"你好";
        SysFreeString(first);
        expect(first_matches,"NIHK should lead with 你好");
        expect(store->text.empty(),"uncommitted text mutated the host");
        press(VK_SPACE,true);
        expect(store->text==L"你好","Chinese text not committed through TSF");
        type("NIX");press(VK_BACK,true);press(VK_ESCAPE,true);
        expect(store->text==L"你好","Escape should not mutate host text");
        type("VSGO");press('1',true);
        expect(store->text==L"你好中国","numeric candidate selection did not use TSF");
        HWND secret=CreateWindowExW(0,L"EDIT",L"",WS_POPUP|ES_PASSWORD,0,0,16,16,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        expect(secret!=nullptr,"password test window");
        store->window=secret;
        press('N',false);
        DestroyWindow(secret);
        store->window=nullptr;
        expect(store->text==L"你好中国","protected input changed text");
        std::cout<<"PASS: real TSF context, candidate list, Space/1 commit, Backspace/Escape, password bypass\n";
    } catch(...) {
        tip->Deactivate();doc->Pop(TF_POPF_ALL);thread->Deactivate();
        throw;
    }
    ok(tip->Deactivate(),"deactivate TIP");
    ok(doc->Pop(TF_POPF_ALL),"pop TSF context");
    ok(thread->Deactivate(),"deactivate TSF thread manager");
    ui.Reset();keys.Reset();tip.Reset();factory.Reset();
    expect(can()==S_OK,"check COM lifetime");
}

int wmain(int argc,wchar_t** argv) {
    try {
        auto path=hlwin::module_path(nullptr).parent_path();
        auto model=argc>1?std::filesystem::path(argv[1]):path/L"model";
#ifdef _WIN64
        auto dll=argc>2?std::filesystem::path(argv[2]):path/L"HLIME64.dll";
#else
        auto dll=argc>2?std::filesystem::path(argv[2]):path/L"HLIME32.dll";
#endif
        ok(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM initialize");
        try { tsf_test(dll); } catch(...) {CoUninitialize();throw;}
        CoUninitialize();
        hlwin::Decoder decoder(model);
        for(auto data : {std::pair{"nihk",L"你好"},std::pair{"vsgo",L"中国"}}) {
            auto results=decoder.query(data.first,L"");
            expect(!results.empty()&&results[0].text==data.second,"wrong compact model first candidate");
            std::cout<<data.first<<" => "<<hlwin::utf8(results[0].text)<<"\n";
        }
        std::cout<<"PASS: native compact engine and TSF DLL class factory\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<"\n";return 1;}
}