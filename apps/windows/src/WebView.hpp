#pragma once
#include <windows.h>
#include <wrl/client.h>
#include <WebView2.h>
#include <atomic>
#include <memory>
#include <utility>

namespace koma::windows {
// Small COM delegate usable with the unmodified WebView2 SDK under MSVC
// or MinGW. The SDK retains each interface for the lifetime of its subscription.
template<class I,class F,class Method=decltype(&I::Invoke)> struct Delegate;
template<class I,class F,class... Args>
struct Delegate<I,F,HRESULT (STDMETHODCALLTYPE I::*)(Args...)> final : I {
    std::atomic<ULONG> count{1};
    const IID& iid;
    F function;
    Delegate(const IID& id,F f) : iid(id),function(std::move(f)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if (!out) return E_POINTER;
        *out=nullptr;
        if (id!=IID_IUnknown && id!=iid) return E_NOINTERFACE;
        *out=static_cast<I*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++count; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG value=--count;
        if (!value) delete this;
        return value;
    }
    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override {
        try { return function(args...); }
        catch (...) { return E_FAIL; }
    }
};
template<class I,class F>
Microsoft::WRL::ComPtr<I> delegate(const IID& id,F f) {
    Microsoft::WRL::ComPtr<I> result;
    result.Attach(new Delegate<I,F>(id,std::move(f)));
    return result;
}
#define KOMA_EVENT(I,...) ::koma::windows::delegate<I>(IID_##I,__VA_ARGS__).Get()
struct WebString {
    LPWSTR value=nullptr;
    WebString()=default;
    WebString(const WebString&)=delete;
    WebString& operator=(const WebString&)=delete;
    ~WebString() { CoTaskMemFree(value); }
    const wchar_t* get() const { return value?value:L""; }
};
} // namespace koma::windows
