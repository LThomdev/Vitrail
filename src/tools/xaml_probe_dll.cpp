// xaml_probe.dll: a read-only development probe for shell XAML processes. Two ways in:
//  - xaml_probe.exe <process> --remote: XAML Diagnostics loads it (works for explorer.exe only; Start
//    and the flyouts answer ERROR_NOT_FOUND, from outside and from inside alike).
//  - xaml_probe.exe <process> [thread]: a WH_GETMESSAGE hook loads it on that thread (ProbeHook). On the
//    XAML thread it walks the tree directly: Window::Current() for Start, and for XAML islands (Quick
//    Settings) the root of whatever gets focus next (FocusManager::GotFocus).
// It writes types, names, sizes and backgrounds to %LOCALAPPDATA%\Vitrail\probe-<process>-<copy>.txt
// and changes nothing. It pins itself, so it stays loaded until that process restarts.

#include <windows.h>

#include <ocidl.h>
#include <shlobj.h>
#include <xamlom.h>

#undef GetCurrentTime
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Media.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

// {85666CC3-51E1-4B9A-9D98-AA12712D5872}
constexpr CLSID kProbeClsid = {0x85666cc3, 0x51e1, 0x4b9a, {0x9d, 0x98, 0xaa, 0x12, 0x71, 0x2d, 0x58, 0x72}};

extern "C" IMAGE_DOS_HEADER __ImageBase;

HANDLE g_file = INVALID_HANDLE_VALUE;
SRWLOCK g_lock = SRWLOCK_INIT;

void Write(const std::wstring& line) {
  AcquireSRWLockExclusive(&g_lock);
  if (g_file == INVALID_HANDLE_VALUE) {
    PWSTR local = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
      wchar_t exe[MAX_PATH] = {};
      GetModuleFileNameW(nullptr, exe, MAX_PATH);
      std::wstring name = exe;
      name = name.substr(name.find_last_of(L'\\') + 1);
      name = name.substr(0, name.find_last_of(L'.'));
      // Each loaded copy of the probe writes its own file: an earlier copy stays loaded with its file open.
      wchar_t self[MAX_PATH] = {};
      GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), self, MAX_PATH);
      std::wstring copy = self;
      copy = copy.substr(copy.find_last_of(L'\\') + 1);
      copy = copy.substr(0, copy.find_last_of(L'.'));
      const std::wstring path = std::wstring(local) + L"\\Vitrail\\probe-" + name + L"-" + copy + L".txt";
      g_file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
      CoTaskMemFree(local);
    }
  }
  if (g_file != INVALID_HANDLE_VALUE) {
    const std::wstring text = line + L"\r\n";
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(bytes, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), utf8.data(), bytes, nullptr, nullptr);
    DWORD written = 0;
    WriteFile(g_file, utf8.data(), bytes, &written, nullptr);
  }
  ReleaseSRWLockExclusive(&g_lock);
}

std::wstring Str(BSTR s) { return s ? std::wstring(s, SysStringLen(s)) : std::wstring(); }

struct Watcher : winrt::implements<Watcher, IVisualTreeServiceCallback2, winrt::non_agile> {
  HRESULT __stdcall OnVisualTreeChange(ParentChildRelation relation, VisualElement element,
                                       VisualMutationType mutation) noexcept override {
    wchar_t head[96];
    swprintf_s(head, L"%s %llu %llu %u ", mutation == Add ? L"+" : L"-",
               static_cast<unsigned long long>(relation.Parent), static_cast<unsigned long long>(relation.Child),
               relation.ChildIndex);
    Write(head + Str(element.Type) + L" #" + Str(element.Name) + L" [" + std::to_wstring(element.NumChildren) + L"]");
    return S_OK;
  }
  HRESULT __stdcall OnElementStateChanged(InstanceHandle, VisualElementState, LPCWSTR) noexcept override {
    return S_OK;
  }
};

winrt::com_ptr<IXamlDiagnostics> g_diagnostics;
winrt::com_ptr<IVisualTreeServiceCallback2> g_watcher;

DWORD WINAPI AdviseThread(LPVOID) {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const HRESULT hr = g_diagnostics.as<IVisualTreeService3>()->AdviseVisualTreeChange(g_watcher.get());
  wchar_t line[64];
  swprintf_s(line, L"# AdviseVisualTreeChange: 0x%08X", static_cast<unsigned>(hr));
  Write(line);
  return 0;
}

struct Site : winrt::implements<Site, IObjectWithSite, winrt::non_agile> {
  HRESULT __stdcall SetSite(IUnknown* site) noexcept override {
    if (!site || g_diagnostics) return S_OK;
    if (FAILED(site->QueryInterface(IID_PPV_ARGS(g_diagnostics.put())))) return E_NOINTERFACE;
    g_watcher = winrt::make<Watcher>();
    Write(L"# probe attached");
    // AdviseVisualTreeChange deadlocks on the XAML thread.
    if (HANDLE thread = CreateThread(nullptr, 0, AdviseThread, nullptr, 0, nullptr)) CloseHandle(thread);
    return S_OK;
  }
  HRESULT __stdcall GetSite(REFIID, void** site) noexcept override {
    *site = nullptr;
    return E_FAIL;
  }
};

struct Factory : winrt::implements<Factory, IClassFactory, winrt::non_agile> {
  HRESULT __stdcall CreateInstance(IUnknown* outer, REFIID riid, void** object) noexcept override {
    *object = nullptr;
    if (outer) return CLASS_E_NOAGGREGATION;
    return winrt::make<Site>().as<IUnknown>()->QueryInterface(riid, object);
  }
  HRESULT __stdcall LockServer(BOOL) noexcept override { return S_OK; }
};

namespace wux = winrt::Windows::UI::Xaml;

std::wstring BrushText(const wux::Media::Brush& brush) {
  if (!brush) return L"";
  std::wstring text = std::wstring(winrt::get_class_name(brush));
  wchar_t color[32] = {};
  if (auto solid = brush.try_as<wux::Media::SolidColorBrush>()) {
    const auto c = solid.Color();
    swprintf_s(color, L" #%02X%02X%02X%02X", c.A, c.R, c.G, c.B);
  } else if (auto acrylic = brush.try_as<wux::Media::AcrylicBrush>()) {
    const auto c = acrylic.TintColor();
    swprintf_s(color, L" tint #%02X%02X%02X%02X op %.2f", c.A, c.R, c.G, c.B, acrylic.TintOpacity());
  }
  return text + color;
}

int g_count = 0;

void DumpElement(const wux::DependencyObject& element, int depth) {
  if (!element || depth > 80 || g_count > 6000) return;
  ++g_count;
  std::wstring line(depth * 2, L' ');
  line += winrt::get_class_name(element);
  if (auto fe = element.try_as<wux::FrameworkElement>()) {
    if (!fe.Name().empty()) line += L" #" + std::wstring(fe.Name());
    wchar_t size[48];
    swprintf_s(size, L" %.0fx%.0f", fe.ActualWidth(), fe.ActualHeight());
    line += size;
    if (fe.Visibility() == wux::Visibility::Collapsed) line += L" collapsed";
  }
  wux::Media::Brush brush{nullptr};
  if (auto panel = element.try_as<wux::Controls::Panel>()) brush = panel.Background();
  else if (auto border = element.try_as<wux::Controls::Border>()) brush = border.Background();
  else if (auto control = element.try_as<wux::Controls::Control>()) brush = control.Background();
  if (brush) line += L" bg=" + BrushText(brush);
  Write(line);
  const int children = wux::Media::VisualTreeHelper::GetChildrenCount(element);
  for (int i = 0; i < children; ++i) DumpElement(wux::Media::VisualTreeHelper::GetChild(element, i), depth + 1);
}

wux::DependencyObject RootOf(wux::DependencyObject element) {
  wux::DependencyObject root = element;
  while (element) {
    root = element;
    element = wux::Media::VisualTreeHelper::GetParent(element);
  }
  return root;
}

// Runs on the hooked (XAML) thread: walks the window's tree and its open popups directly.
void DumpFromUiThread() {
  try {
    const auto window = wux::Window::Current();
    if (!window) {
      Write(L"# no Window::Current on this thread");
      return;
    }
    Write(window.Content() ? L"# Window::Current content:" : L"# Window::Current has no content");
    DumpElement(window.Content(), 0);
    // XAML islands (Quick Settings): no window content; climb from the focused element instead.
    if (!window.Content()) {
      auto focused = wux::Input::FocusManager::GetFocusedElement().try_as<wux::DependencyObject>();
      Write(focused ? L"# focused element found, climbing to the root" : L"# no focused element");
      DumpElement(RootOf(focused), 0);
      // Focus moves into the island when it next opens: dump each new root then.
      wux::Input::FocusManager::GotFocus([](auto&&, const wux::Input::FocusManagerGotFocusEventArgs& args) {
        try {
          const auto root = RootOf(args.NewFocusedElement());
          static std::vector<void*> seen;
          void* id = winrt::get_abi(root);
          if (!root || std::find(seen.begin(), seen.end(), id) != seen.end()) return;
          seen.push_back(id);
          Write(L"# GotFocus: new root");
          g_count = 0;
          DumpElement(root, 0);
          if (auto ui = root.try_as<wux::UIElement>(); ui && ui.XamlRoot()) {
            for (const auto& popup : wux::Media::VisualTreeHelper::GetOpenPopupsForXamlRoot(ui.XamlRoot())) {
              Write(L"# open popup:");
              DumpElement(popup.Child(), 1);
            }
          }
          Write(L"# dumped " + std::to_wstring(g_count) + L" elements");
        } catch (...) {
          Write(L"# GotFocus dump failed");
        }
      });
      Write(L"# subscribed to FocusManager::GotFocus");
    }
    for (const auto& popup : wux::Media::VisualTreeHelper::GetOpenPopups(window)) {
      Write(L"# open popup:");
      DumpElement(popup.Child(), 1);
    }
    Write(L"# dumped " + std::to_wstring(g_count) + L" elements");
  } catch (const winrt::hresult_error& e) {
    wchar_t line[128];
    swprintf_s(line, L"# UI-thread dump failed: 0x%08X ", static_cast<unsigned>(e.code()));
    Write(line + std::wstring(e.message()));
  } catch (...) {
    Write(L"# UI-thread dump failed");
  }
}

HMODULE g_module = nullptr;
LONG g_started = 0;

using InitializeXamlDiagnosticsExFn = HRESULT(WINAPI*)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, CLSID, LPCWSTR);

// Runs in the target process after the hook loaded this DLL: connects XAML Diagnostics from inside.
DWORD WINAPI InProcessThread(LPVOID) {
  wchar_t path[MAX_PATH] = {};
  GetModuleFileNameW(g_module, path, MAX_PATH);
  HMODULE xaml = GetModuleHandleW(L"Windows.UI.Xaml.dll");
  const auto initialize =
      xaml ? reinterpret_cast<InitializeXamlDiagnosticsExFn>(GetProcAddress(xaml, "InitializeXamlDiagnosticsEx")) : nullptr;
  HRESULT hr = E_NOINTERFACE;
  // Variants: the diagnostics DLL argument as nullptr or L"", and many endpoint names (a name some
  // earlier connection still holds can fail with ERROR_NOT_FOUND as well as ERROR_ALREADY_EXISTS).
  for (int variant = 0; initialize && variant < 2; ++variant) {
    for (int endpoint = 1; endpoint <= 40; ++endpoint) {
      wchar_t name[48];
      swprintf_s(name, L"VitrailProbeIn%d_%lu", endpoint, GetCurrentProcessId());
      hr = initialize(name, GetCurrentProcessId(), variant ? L"" : nullptr, path, kProbeClsid, nullptr);
      if (endpoint <= 2 || SUCCEEDED(hr)) {
        wchar_t line[128];
        swprintf_s(line, L"# in-process InitializeXamlDiagnosticsEx(%s, dll arg %s, thread %lu): 0x%08X", name,
                   variant ? L"empty" : L"null", GetCurrentThreadId(), static_cast<unsigned>(hr));
        Write(line);
      }
      if (hr != HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS) && hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) break;
    }
    if (SUCCEEDED(hr)) break;
  }
  wchar_t line[96];
  swprintf_s(line, L"# in-process InitializeXamlDiagnosticsEx final: 0x%08X", static_cast<unsigned>(hr));
  Write(line);
  return 0;
}

}  // namespace

// WH_GETMESSAGE hook procedure. Windows loads this DLL into the hooked thread's process to call it.
// The first call pins the DLL (it must outlive the hook: XAML will hold objects from it) and starts
// the in-process connection.
extern "C" LRESULT CALLBACK ProbeHook(int code, WPARAM wp, LPARAM lp) {
  if (InterlockedExchange(&g_started, 1) == 0) {
    HMODULE pinned = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCWSTR>(&ProbeHook), &pinned);
    Write(L"# loaded by the hook");
    DumpFromUiThread();
    if (HANDLE thread = CreateThread(nullptr, 0, InProcessThread, nullptr, 0, nullptr)) CloseHandle(thread);
  }
  return CallNextHookEx(nullptr, code, wp, lp);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    g_module = instance;
    DisableThreadLibraryCalls(instance);
  }
  return TRUE;
}

_Check_return_ STDAPI DllGetClassObject(_In_ REFCLSID clsid, _In_ REFIID riid, _Outptr_ LPVOID* object) {
  *object = nullptr;
  if (clsid != kProbeClsid) return CLASS_E_CLASSNOTAVAILABLE;
  return winrt::make<Factory>().as<IUnknown>()->QueryInterface(riid, object);
}

__control_entrypoint(DllExport) STDAPI DllCanUnloadNow() { return S_FALSE; }
