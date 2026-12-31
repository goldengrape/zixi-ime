#include "core.hpp"
#include "id.hpp"
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
namespace hlwin {
extern HMODULE module;
constexpr const GUID* categories[]{&GUID_TFCAT_TIP_KEYBOARD,&GUID_TFCAT_TIPCAP_UIELEMENTENABLED};

struct ComScope {
    HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    ~ComScope(){if(SUCCEEDED(hr))CoUninitialize();}
};

std::wstring cls_key() {
    wchar_t id[39]{};
    StringFromGUID2(tip_id,id,39);
    return std::wstring(L"SOFTWARE\\Classes\\CLSID\\")+id;
}

HRESULT cls_register(REGSAM view,const std::filesystem::path& dll) {
    auto path=cls_key();
    HKEY key=nullptr;
    LSTATUS e=RegCreateKeyExW(HKEY_LOCAL_MACHINE,path.c_str(),0,nullptr,0,KEY_WRITE|view,nullptr,&key,nullptr);
    if(e!=ERROR_SUCCESS)return HRESULT_FROM_WIN32(e);
    e=RegSetValueExW(key,nullptr,0,REG_SZ,reinterpret_cast<const BYTE*>(name),sizeof(name));
    if(e==ERROR_SUCCESS) {
        HKEY inproc=nullptr;
        e=RegCreateKeyExW(key,L"InprocServer32",0,nullptr,0,KEY_WRITE|view,nullptr,&inproc,nullptr);
        if(e==ERROR_SUCCESS) {
            const auto value=dll.wstring();
            e=RegSetValueExW(inproc,nullptr,0,REG_SZ,reinterpret_cast<const BYTE*>(value.c_str()),DWORD((value.size()+1)*sizeof(wchar_t)));
            constexpr wchar_t apartment[]=L"Apartment";
            if(e==ERROR_SUCCESS)e=RegSetValueExW(inproc,L"ThreadingModel",0,REG_SZ,reinterpret_cast<const BYTE*>(apartment),sizeof(apartment));
            RegCloseKey(inproc);
        }
    }
    RegCloseKey(key);
    return HRESULT_FROM_WIN32(e);
}

HRESULT cls_unregister(REGSAM view) {
    HKEY parent=nullptr;
    auto e=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Classes\\CLSID",0,KEY_WRITE|KEY_READ|view,&parent);
    if(e==ERROR_SUCCESS) {
        wchar_t id[39]{};
        StringFromGUID2(tip_id,id,39);
        e=RegDeleteTreeW(parent,id);
        RegCloseKey(parent);
    }
    return e==ERROR_FILE_NOT_FOUND?S_OK:HRESULT_FROM_WIN32(e);
}

HRESULT register_tip(BOOL install) {
    ComScope com;
    if(FAILED(com.hr)&&com.hr!=RPC_E_CHANGED_MODE)return com.hr;
    ComPtr<ITfInputProcessorProfileMgr> profiles;
    ComPtr<ITfCategoryMgr> category;
    HRESULT hr=CoCreateInstance(CLSID_TF_InputProcessorProfiles,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&profiles));
    if(FAILED(hr))return hr;
    hr=CoCreateInstance(CLSID_TF_CategoryMgr,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&category));
    if(FAILED(hr))return hr;
    if(!install) {
        for(auto id:categories) category->UnregisterCategory(tip_id,*id,tip_id);
        return profiles->UnregisterProfile(tip_id,tip_language,profile_id,0);
    }
    const auto dll=module_path(module).wstring();
    hr=profiles->RegisterProfile(tip_id,tip_language,profile_id,name,ARRAYSIZE(name)-1,
                                  dll.c_str(),ULONG(dll.size()),0,nullptr,0,FALSE,0);
    if(FAILED(hr))return hr;
    for(auto id:categories) {
        hr=category->RegisterCategory(tip_id,*id,tip_id);
        if(FAILED(hr)) {
            for(auto registered:categories) category->UnregisterCategory(tip_id,*registered,tip_id);
            profiles->UnregisterProfile(tip_id,tip_language,profile_id,0);
            return hr;
        }
    }
    return S_OK;
}
} // namespace hlwin

extern "C" HRESULT WINAPI DllRegisterServer() {
    using namespace hlwin;
#ifndef _WIN64
    // The architecture-neutral setup intentionally registers both COM views from x64.
    return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
#else
    try {
        auto dll=module_path(module);
        auto dll32=dll.parent_path()/L"HLIME32.dll";
        if(!std::filesystem::is_regular_file(dll32)) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
        auto hr=cls_register(KEY_WOW64_64KEY,dll);
        if(SUCCEEDED(hr)) hr=cls_register(KEY_WOW64_32KEY,dll32);
        if(SUCCEEDED(hr)) hr=register_tip(TRUE);
        if(FAILED(hr)) {cls_unregister(KEY_WOW64_32KEY);cls_unregister(KEY_WOW64_64KEY);}
        return hr;
    } catch(...) {return E_FAIL;}
#endif
}

extern "C" HRESULT WINAPI DllUnregisterServer() {
    using namespace hlwin;
#ifndef _WIN64
    return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
#else
    try {
        register_tip(FALSE);
        auto x86=cls_unregister(KEY_WOW64_32KEY);
        auto x64=cls_unregister(KEY_WOW64_64KEY);
        return FAILED(x86)?x86:x64;
    } catch(...) {return E_FAIL;}
#endif
}
