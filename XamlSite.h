#pragma once
#define NOMINMAX
#include <windows.h>
#include <ocidl.h>
#include <xamlom.h>
#undef GetCurrentTime
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.System.Threading.h>

namespace x = winrt::Windows::UI::Xaml;
namespace c = x::Controls;
using Tree = x::Media::VisualTreeHelper;

// Implemented by the clock. Never block the shell thread in this callback.
void onClockText(c::TextBlock const& time);

struct Observer : winrt::implements<Observer, IVisualTreeServiceCallback2, winrt::non_agile> {
    winrt::com_ptr<IXamlDiagnostics> diagnostics;
    DWORD primary = GetWindowThreadProcessId(FindWindowW(L"Shell_TrayWnd", nullptr), nullptr);
    explicit Observer(winrt::com_ptr<IXamlDiagnostics> d) : diagnostics(std::move(d)) {}

    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle, VisualElementState,
                                                     LPCWSTR) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation, VisualElement e,
                                                VisualMutationType change) noexcept override {
        if (change != Add || GetCurrentThreadId() != primary || !e.Type ||
            !wcsstr(e.Type, L"TextBlock")) return S_OK;
        try {
            winrt::Windows::Foundation::IInspectable object{nullptr};
            winrt::check_hresult(diagnostics->GetIInspectableFromHandle(e.Handle,
                reinterpret_cast<::IInspectable**>(winrt::put_abi(object))));
            auto text = object.try_as<c::TextBlock>();
            if (text && text.Name() == L"TimeInnerTextBlock") onClockText(text);
        } catch (...) { /* XAML elements can disappear during enumeration. */ }
        return S_OK;
    }
};

struct Site : winrt::implements<Site, IObjectWithSite> {
    winrt::com_ptr<IUnknown> site;
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* value) noexcept override {
        try {
            site.copy_from(value);
            if (!value) return S_OK;
            auto service = site.as<IVisualTreeService3>();
            auto observer = winrt::make_self<Observer>(site.as<IXamlDiagnostics>());
            // Enumerate once. Keep no global subscription to Explorer's visual tree.
            winrt::Windows::System::Threading::ThreadPool::RunAsync(
                [service, observer](auto&&) noexcept {
                    if (SUCCEEDED(service->AdviseVisualTreeChange(observer.get())))
                        service->UnadviseVisualTreeChange(observer.get());
                });
            return S_OK;
        } catch (...) { return winrt::to_hresult(); }
    }
    HRESULT STDMETHODCALLTYPE GetSite(REFIID id, void** result) noexcept override {
        return site ? site->QueryInterface(id, result) : E_FAIL;
    }
};

struct Factory : winrt::implements<Factory, IClassFactory> {
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID id, void** result) noexcept override {
        if (outer) return CLASS_E_NOAGGREGATION;
        try { return winrt::make_self<Site>()->QueryInterface(id, result); }
        catch (...) { return winrt::to_hresult(); }
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override { return S_OK; }
};

#pragma comment(linker, "/EXPORT:DllGetClassObject=ClockClassFactory,PRIVATE")
extern "C" HRESULT __stdcall ClockClassFactory(REFCLSID cls, REFIID id, void** result) noexcept {
    if (cls != clockId) return CLASS_E_CLASSNOTAVAILABLE;
    try { return winrt::make_self<Factory>()->QueryInterface(id, result); }
    catch (...) { return winrt::to_hresult(); }
}
