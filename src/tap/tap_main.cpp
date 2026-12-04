// Entry points of VitrailTap.dll. XAML Diagnostics loads this DLL into explorer.exe, creates the
// object registered under CLSID_VitrailTap and hands it the diagnostics interface via SetSite.

#include "../shared/log.h"
#include "../shared/protocol.h"
#include "controller.h"

namespace vitrail::tap {

HMODULE g_module = nullptr;

namespace {

struct TapSite : winrt::implements<TapSite, IObjectWithSite, winrt::non_agile> {
  HRESULT __stdcall SetSite(IUnknown* site) noexcept override {
    if (!site) return S_OK;
    try {
      winrt::com_ptr<IXamlDiagnostics> diagnostics;
      winrt::check_hresult(site->QueryInterface(IID_PPV_ARGS(diagnostics.put())));
      Controller::Get().Start(std::move(diagnostics));
      return S_OK;
    } catch (...) {
      const HRESULT hr = winrt::to_hresult();
      Log(L"SetSite failed: 0x%08X", static_cast<unsigned>(hr));
      return hr;
    }
  }

  HRESULT __stdcall GetSite(REFIID, void** site) noexcept override {
    *site = nullptr;
    return E_FAIL;
  }
};

struct TapClassFactory : winrt::implements<TapClassFactory, IClassFactory, winrt::non_agile> {
  HRESULT __stdcall CreateInstance(IUnknown* outer, REFIID riid, void** object) noexcept override {
    *object = nullptr;
    if (outer) return CLASS_E_NOAGGREGATION;
    try {
      return winrt::make<TapSite>().as<IUnknown>()->QueryInterface(riid, object);
    } catch (...) {
      return winrt::to_hresult();
    }
  }

  HRESULT __stdcall LockServer(BOOL) noexcept override { return S_OK; }
};

}  // namespace
}  // namespace vitrail::tap

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    vitrail::tap::g_module = instance;
    DisableThreadLibraryCalls(instance);
    vitrail::SetLogFileName(L"tap.log");
  }
  return TRUE;
}

_Check_return_ STDAPI DllGetClassObject(_In_ REFCLSID clsid, _In_ REFIID riid, _Outptr_ LPVOID* object) {
  *object = nullptr;
  vitrail::Log(L"DllGetClassObject called.");
  if (clsid != vitrail::CLSID_VitrailTap) return CLASS_E_CLASSNOTAVAILABLE;
  try {
    return winrt::make<vitrail::tap::TapClassFactory>().as<IUnknown>()->QueryInterface(riid, object);
  } catch (...) {
    return winrt::to_hresult();
  }
}

// The DLL unloads itself (see Controller::Unload), never through COM.
__control_entrypoint(DllExport) STDAPI DllCanUnloadNow() { return S_FALSE; }
