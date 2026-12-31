#pragma once
// Minimal TSF test client. Its single text store stays in this process; no
// real application window, profile registration, or simulated keyboard input.
#include <textstor.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>
#include <string>

struct TestStore final : ITextStoreACP {
    using Sink=Microsoft::WRL::ComPtr<ITextStoreACPSink>;
    ULONG refs=1;
    Sink sink;
    std::wstring text;
    LONG start=0,end=0;
    DWORD lock=0,mask=0;
    HWND window=nullptr;
    STDMETHODIMP QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        *out=nullptr;
        if(id!=IID_IUnknown && id!=__uuidof(ITextStoreACP))return E_NOINTERFACE;
        *out=static_cast<ITextStoreACP*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override{auto n=--refs;if(!n)delete this;return n;}
    STDMETHODIMP AdviseSink(REFIID id,IUnknown* client,DWORD flags) override {
        if(id!=__uuidof(ITextStoreACPSink)||!client)return E_INVALIDARG;
        mask=flags;return client->QueryInterface(IID_PPV_ARGS(&sink));
    }
    STDMETHODIMP UnadviseSink(IUnknown*) override {sink.Reset();mask=0;return S_OK;}
    STDMETHODIMP RequestLock(DWORD flags,HRESULT* result) override {
        if(!result)return E_POINTER;
        if(lock) {*result=TS_E_SYNCHRONOUS;return S_OK;}
        if(!sink){*result=E_FAIL;return S_OK;}
        lock=flags;
        *result=sink->OnLockGranted(flags);
        lock=0;
        return S_OK;
    }
    STDMETHODIMP GetStatus(TS_STATUS* status) override {*status={0,TS_SS_NOHIDDENTEXT};return S_OK;}
    STDMETHODIMP QueryInsert(LONG a,LONG b,ULONG, LONG* x,LONG* y) override {
        if(a<0||b<a||b>LONG(text.size()))return TS_E_INVALIDPOS;
        *x=a;*y=b;return S_OK;
    }
    STDMETHODIMP GetSelection(ULONG index,ULONG count,TS_SELECTION_ACP* out,ULONG* actual) override {
        if(!lock)return TS_E_NOLOCK;
        *actual=0;
        if(count && (index==0 || index==TS_DEFAULT_SELECTION)) {
            *out={start,end,{TS_AE_END,FALSE}};*actual=1;
        }
        return S_OK;
    }
    STDMETHODIMP SetSelection(ULONG count,const TS_SELECTION_ACP* selection) override {
        if((lock&TS_LF_READWRITE)!=TS_LF_READWRITE)return TS_E_NOLOCK;
        if(count!=1)return E_INVALIDARG;
        start=selection->acpStart;end=selection->acpEnd;return S_OK;
    }
    STDMETHODIMP GetText(LONG a,LONG b,WCHAR* dst,ULONG capacity,ULONG* n,TS_RUNINFO* runs,ULONG run_capacity,ULONG* rs,LONG* next) override {
        if(!lock)return TS_E_NOLOCK;
        if(b==-1)b=LONG(text.size());
        if(a<0||b<a||b>LONG(text.size()))return TS_E_INVALIDPOS;
        *n=std::min(ULONG(b-a),capacity);
        if(*n && dst)std::copy_n(text.data()+a,*n,dst);
        *next=a+*n;*rs=0;
        if(run_capacity && b>a) {
            runs[0]={capacity?*n:ULONG(b-a),TS_RT_PLAIN};*rs=1;
            if(!capacity)*next=b;
        }
        return S_OK;
    }
    STDMETHODIMP SetText(DWORD,LONG a,LONG b,const WCHAR* s,ULONG n,TS_TEXTCHANGE* change) override {
        if((lock&TS_LF_READWRITE)!=TS_LF_READWRITE)return TS_E_NOLOCK;
        if(a<0||b<a||b>LONG(text.size()))return TS_E_INVALIDPOS;
        text.replace(a,b-a,s?s:L"",n);
        if(change)*change={a,b,a+LONG(n)};
        return S_OK;
    }
    STDMETHODIMP GetFormattedText(LONG,LONG,IDataObject**) override {return E_NOTIMPL;}
    STDMETHODIMP GetEmbedded(LONG,REFGUID,REFIID,IUnknown**) override {return E_NOTIMPL;}
    STDMETHODIMP QueryInsertEmbedded(const GUID*,const FORMATETC*,BOOL* allowed) override {*allowed=FALSE;return S_OK;}
    STDMETHODIMP InsertEmbedded(DWORD,LONG,LONG,IDataObject*,TS_TEXTCHANGE*) override {return E_NOTIMPL;}
    STDMETHODIMP InsertTextAtSelection(DWORD flags,const WCHAR* s,ULONG n,LONG* a,LONG* b,TS_TEXTCHANGE* change) override {
        LONG x=start,y=end;
        if(flags&TS_IAS_QUERYONLY) {
            if(!lock)return TS_E_NOLOCK;
            if(a)*a=x;if(b)*b=y;
            return S_OK;
        }
        auto hr=SetText(0,x,y,s,n,change);
        if(FAILED(hr))return hr;
        if(a)*a=x;if(b)*b=x+LONG(n);
        start=end=x+LONG(n);
        return S_OK;
    }
    STDMETHODIMP InsertEmbeddedAtSelection(DWORD,IDataObject*,LONG*,LONG*,TS_TEXTCHANGE*) override {return E_NOTIMPL;}
    STDMETHODIMP RequestSupportedAttrs(DWORD,ULONG,const TS_ATTRID*) override {return S_OK;}
    STDMETHODIMP RequestAttrsAtPosition(LONG,ULONG,const TS_ATTRID*,DWORD) override {return S_OK;}
    STDMETHODIMP RequestAttrsTransitioningAtPosition(LONG,ULONG,const TS_ATTRID*,DWORD) override {return S_OK;}
    STDMETHODIMP FindNextAttrTransition(LONG,LONG halt,ULONG,const TS_ATTRID*,DWORD,LONG* next,BOOL* found,LONG* offset) override {
        *next=halt;*found=FALSE;*offset=halt;return S_OK;
    }
    STDMETHODIMP RetrieveRequestedAttrs(ULONG,TS_ATTRVAL*,ULONG* count) override {*count=0;return S_OK;}
    STDMETHODIMP GetEndACP(LONG* out) override {*out=LONG(text.size());return S_OK;}
    STDMETHODIMP GetActiveView(TsViewCookie* view) override {*view=1;return S_OK;}
    STDMETHODIMP GetACPFromPoint(TsViewCookie,const POINT*,DWORD,LONG*) override {return TS_E_INVALIDPOINT;}
    STDMETHODIMP GetTextExt(TsViewCookie,LONG,LONG,RECT* out,BOOL* clipped) override {
        *out={};*clipped=FALSE;return TS_E_NOLAYOUT;
    }
    STDMETHODIMP GetScreenExt(TsViewCookie,RECT* out) override {*out={0,0,640,480};return S_OK;}
    STDMETHODIMP GetWnd(TsViewCookie,HWND* out) override {*out=window;return S_OK;}
};
