#include "controller.h"

#include <oleauto.h>

#include <cwchar>
#include <string>

#include "../shared/log.h"
#include "../shared/paths.h"
#include "../shared/protocol.h"

namespace vitrail::tap {
namespace {

constexpr UINT WM_TAP_HOST_GONE = WM_APP + 40;  // posted by the host-exit wait callback
constexpr UINT WM_TAP_APPLY = WM_APP + 41;      // style any taskbar found but not yet styled
constexpr UINT WM_TAP_RELAYOUT = WM_APP + 42;   // reposition pills after a layout change (coalesced)
constexpr UINT_PTR kApplyRetryTimer = 1;
// Explorer finishes some moves (an icon dropped in a new place, a button added or removed) with
// composition animations that don't cause a layout pass, so the last one can see them half done. One
// more pass this long after the last layout change catches where things ended up.
constexpr UINT_PTR kSettleTimer = 2;
constexpr UINT kSettleDelay = 400;

struct VisualTreeWatcher : winrt::implements<VisualTreeWatcher, IVisualTreeServiceCallback2, winrt::non_agile> {
  HRESULT __stdcall OnVisualTreeChange(ParentChildRelation relation, VisualElement element,
                                       VisualMutationType mutation) noexcept override {
    if (Controller::Get().ShuttingDown()) return S_OK;
    try {
      Controller::Get().OnVisualTreeChange(relation, element, mutation);
    } catch (...) {
      Log(L"OnVisualTreeChange error 0x%08X", static_cast<unsigned>(winrt::to_hresult()));
    }
    return S_OK;
  }

  HRESULT __stdcall OnElementStateChanged(InstanceHandle, VisualElementState, LPCWSTR) noexcept override {
    return S_OK;
  }
};

bool TypeIs(const VisualElement& element, const wchar_t* type) {
  return element.Type && wcscmp(element.Type, type) == 0;
}

std::wstring Narrow(double v) {
  wchar_t buf[32];
  swprintf_s(buf, L"%.0f", v);
  return buf;
}

std::wstring BrushName(const wuxm::Brush& brush) {
  if (!brush) return L"null";
  std::wstring name(winrt::get_class_name(brush));
  if (const auto solid = brush.try_as<wuxm::SolidColorBrush>()) {
    const auto c = solid.Color();
    wchar_t buf[48];
    swprintf_s(buf, L"(#%02X%02X%02X%02X, op %.2f)", c.A, c.R, c.G, c.B, solid.Opacity());
    name += buf;
  }
  return name;
}

void DumpElement(const wux::DependencyObject& obj, const wux::UIElement& root, int depth, std::wstring& out,
                 int& count) {
  if (!obj || depth > 60 || count > 8000) return;
  ++count;
  out.append(static_cast<size_t>(depth) * 2, L' ');
  out += winrt::get_class_name(obj);
  if (const auto fe = obj.try_as<wux::FrameworkElement>()) {
    if (!fe.Name().empty()) {
      out += L" #";
      out += fe.Name();
    }
    out += L"  [";
    try {
      const auto p = fe.TransformToVisual(root).TransformPoint({0, 0});
      out += Narrow(p.X) + L"," + Narrow(p.Y) + L" ";
    } catch (...) {
      out += L"?,? ";
    }
    out += Narrow(fe.ActualWidth()) + L"x" + Narrow(fe.ActualHeight()) + L"]";
    if (fe.Visibility() != wux::Visibility::Visible) out += L" collapsed";
    if (fe.Opacity() < 1.0) out += L" opacity=" + Narrow(fe.Opacity() * 100) + L"%";
    if (const auto clip = fe.Clip()) {
      const auto r = clip.Rect();
      out += L" Clip=" + Narrow(r.X) + L"," + Narrow(r.Y) + L" " + Narrow(r.Width) + L"x" + Narrow(r.Height);
    }
    // The composition clip Explorer puts on each app button. Only there: asking for an element's
    // visual gives it one, and the buttons have theirs already.
    if (fe.Name() == L"TaskListButton") {
      try {
        if (const auto clip = winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(fe).Clip()) {
          out += L" VisualClip=" + std::wstring(winrt::get_class_name(clip));
          if (const auto inset = clip.try_as<wuc::InsetClip>()) {
            out += L"(" + Narrow(inset.LeftInset()) + L"," + Narrow(inset.TopInset()) + L"," +
                   Narrow(inset.RightInset()) + L"," + Narrow(inset.BottomInset()) + L")";
          }
        }
      } catch (...) {
      }
    }    if (const auto shape = obj.try_as<wuxs::Shape>()) out += L" Fill=" + BrushName(shape.Fill());
    if (const auto border = obj.try_as<wuxc::Border>()) out += L" Background=" + BrushName(border.Background());
    if (const auto panel = obj.try_as<wuxc::Panel>()) {
      if (panel.Background()) out += L" Background=" + BrushName(panel.Background());
    }
    if (const auto control = obj.try_as<wuxc::Control>()) {
      if (control.Background()) out += L" Background=" + BrushName(control.Background());
    }
    if (const auto border = obj.try_as<wuxc::Border>()) {
      const auto r = border.CornerRadius();
      if (r.TopLeft != 0 || r.BottomRight != 0) out += L" CornerRadius=" + Narrow(r.TopLeft);
    }
    // Visual states (on template roots): group: state, state*, ... with * marking the current one.
    try {
      for (const auto& group : wux::VisualStateManager::GetVisualStateGroups(fe)) {
        out += L"\r\n";
        out.append(static_cast<size_t>(depth) * 2 + 4, L' ');
        out += L"states " + std::wstring(group.Name()) + L":";
        const auto current = group.CurrentState();
        for (const auto& state : group.States()) {
          out += L" " + std::wstring(state.Name());
          if (current && current == state) out += L"*";
        }
      }
    } catch (...) {
    }
  }
  out += L"\r\n";
  const int n = wuxm::VisualTreeHelper::GetChildrenCount(obj);
  for (int i = 0; i < n; ++i) {
    DumpElement(wuxm::VisualTreeHelper::GetChild(obj, i), root, depth + 1, out, count);
  }
}

}  // namespace

Controller& Controller::Get() {
  // Intentionally never destroyed: it is torn down explicitly in Unload() on the XAML thread.
  static Controller* instance = new Controller();
  return *instance;
}

void Controller::Start(winrt::com_ptr<IXamlDiagnostics> diagnostics) {
  DWORD hostPid = 0;
  BSTR data = nullptr;
  if (SUCCEEDED(diagnostics->GetInitializationData(&data)) && data) {
    if (const wchar_t* p = wcsstr(data, L"host=")) hostPid = wcstoul(p + 5, nullptr, 10);
    SysFreeString(data);
  }
  Log(L"Connected to XAML Diagnostics in explorer.exe (pid %lu), host pid %lu.", GetCurrentProcessId(), hostPid);

  if (diagnostics_) {
    // Already connected (a new host started while this DLL was still loaded): just follow the new host.
    WatchHost(hostPid);
    return;
  }
  diagnostics_ = std::move(diagnostics);
  // Mark this explorer.exe as used (see kTapUsedEventFormat). The handle is deliberately never closed.
  wchar_t used[64];
  swprintf_s(used, kTapUsedEventFormat, GetCurrentProcessId());
  CreateEventW(nullptr, TRUE, TRUE, used);
  settings_ = GlassSettings::Load();
  watcher_ = winrt::make_self<VisualTreeWatcher>().as<IVisualTreeServiceCallback2>();
  WatchHost(hostPid);

  // AdviseVisualTreeChange must not be called on the XAML thread, or it deadlocks.
  if (HANDLE thread = CreateThread(nullptr, 0, AdviseThread, this, 0, nullptr)) CloseHandle(thread);
}

DWORD WINAPI Controller::AdviseThread(LPVOID param) {
  auto* self = static_cast<Controller*>(param);
  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const HRESULT hr = self->diagnostics_.as<IVisualTreeService3>()->AdviseVisualTreeChange(self->watcher_.get());
  Log(L"AdviseVisualTreeChange: 0x%08X", static_cast<unsigned>(hr));
  if (FAILED(hr)) {
    // This connection is unusable (XAML sometimes keeps an endpoint name bound to an earlier session).
    // Drop it and tell the inject helper to try the next endpoint. The DLL stays loaded but idle,
    // because XAML still holds our site object.
    self->watcher_ = nullptr;
    self->diagnostics_ = nullptr;
    self->WatchHost(0);
    if (HANDLE failed = OpenEventW(EVENT_MODIFY_STATE, FALSE, kTapAdviseFailedEvent)) {
      SetEvent(failed);
      CloseHandle(failed);
    }
  }
  if (SUCCEEDED(co)) CoUninitialize();
  return 0;
}

void Controller::OnVisualTreeChange(const ParentChildRelation&, const VisualElement& element,
                                    VisualMutationType mutation) {
  if (mutation != Add) return;
  if (!TypeIs(element, L"Taskbar.TaskbarFrame") && !TypeIs(element, L"SystemTray.SystemTrayFrame")) return;

  wf::IInspectable inspectable;
  winrt::check_hresult(diagnostics_->GetIInspectableFromHandle(
      element.Handle, reinterpret_cast<::IInspectable**>(winrt::put_abi(inspectable))));
  EnsureWindow();
  Log(L"Found %s on thread %lu.", element.Type, GetCurrentThreadId());
  if (const auto ui = inspectable.try_as<wux::UIElement>()) Track(ui);
  if (TypeIs(element, L"Taskbar.TaskbarFrame")) {
    const auto frame = inspectable.as<wux::FrameworkElement>();
    bool known = false;
    for (const auto& s : stylers_) known = known || s->IsFor(frame);
    if (!known) {
      auto styler = std::make_unique<TaskbarStyler>(frame);
      styler->OnLayoutChanged([this] { ScheduleRelayout(); });
      stylers_.push_back(std::move(styler));
    }
  }
  // The frame's children may not exist yet at this point: style it from the message loop.
  PostMessageW(hwnd_, WM_TAP_APPLY, 0, 0);
}

void Controller::ApplyAll() {
  if (dormant_) return;
  bool pending = false;
  for (auto it = stylers_.begin(); it != stylers_.end();) {
    if (!(*it)->Alive()) {
      it = stylers_.erase(it);  // that taskbar was destroyed (e.g. display change)
      continue;
    }
    if (!(*it)->Apply(settings_)) pending = true;
    ++it;
  }
  if (pending && applyRetries_++ < 40) {
    SetTimer(hwnd_, kApplyRetryTimer, 250, nullptr);
  } else if (pending) {
    Log(L"Gave up styling a taskbar: its parts were not found. The tree may have changed in this Windows build.");
  }
}

void Controller::ScheduleRelayout() {
  if (!hwnd_) return;
  SetTimer(hwnd_, kSettleTimer, kSettleDelay, nullptr);  // restarts it: counts from the last change
  if (relayoutPending_) return;
  relayoutPending_ = true;
  PostMessageW(hwnd_, WM_TAP_RELAYOUT, 0, 0);
}

void Controller::UpdateAppsArea() {
  for (const auto& styler : stylers_) {
    if (styler->Primary()) bar_.SetAppsArea(styler->AppsArea());
  }
}

void Controller::Track(const wux::UIElement& element) {
  for (auto it = tracked_.begin(); it != tracked_.end();) {
    const auto existing = it->get();
    if (!existing) {
      it = tracked_.erase(it);
      continue;
    }
    if (existing == element) return;
    ++it;
  }
  tracked_.push_back(winrt::make_weak(element));
}

std::vector<wux::UIElement> Controller::Roots() const {
  std::vector<wux::UIElement> roots;
  for (const auto& weak : tracked_) {
    wux::DependencyObject node = weak.get();
    if (!node) continue;
    while (const auto parent = wuxm::VisualTreeHelper::GetParent(node)) node = parent;
    const auto root = node.try_as<wux::UIElement>();
    if (!root) continue;
    bool seen = false;
    for (const auto& r : roots) seen = seen || r == root;
    if (!seen) roots.push_back(root);
  }
  return roots;
}

void Controller::EnsureWindow() {
  if (hwnd_) return;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = g_module;
  wc.lpszClassName = kTapWindowClass;
  RegisterClassExW(&wc);
  hwnd_ = CreateWindowExW(0, kTapWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_module, nullptr);
  uiThreadId_ = GetCurrentThreadId();
  Log(L"Control window %p created on XAML thread %lu.", hwnd_, uiThreadId_);
}

LRESULT CALLBACK Controller::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  Controller& self = Get();
  try {
    switch (msg) {
      case WM_TAP_DUMP:
        self.DumpTree();
        return 1;
      case WM_TAP_APPLY:
        self.applyRetries_ = 0;
        self.ApplyAll();
        return 0;
      case WM_TIMER:
        if (wp == kApplyRetryTimer) {
          KillTimer(hwnd, kApplyRetryTimer);
          self.ApplyAll();
        } else if (wp == kSettleTimer) {
          KillTimer(hwnd, kSettleTimer);
          for (const auto& styler : self.stylers_) styler->UpdateLayout();
          if (self.bar_.Raised() == BarOverFullscreen::Apps) self.UpdateAppsArea();
        }
        return 0;
      case WM_TAP_RELAYOUT:
        self.relayoutPending_ = false;
        for (const auto& styler : self.stylers_) styler->UpdateLayout();
        if (self.bar_.Raised() == BarOverFullscreen::Apps) self.UpdateAppsArea();
        return 0;
      case WM_TAP_HOLE:
        if (!self.dormant_) {
          self.bar_.SetHole(static_cast<size_t>(wp >> 32), {static_cast<short>(LOWORD(wp)), static_cast<short>(LOWORD(lp)),
                                                            static_cast<short>(HIWORD(wp)), static_cast<short>(HIWORD(lp))});
        }
        return 0;
      case WM_TAP_RAISE:
        if (self.dormant_) return 0;
        self.UpdateAppsArea();  // first, so the rest of the taskbar never shows
        self.bar_.Raise(static_cast<BarOverFullscreen>(wp));
        return 0;
      case WM_TAP_RELOAD:
        Log(L"Reloading settings.");
        self.settings_ = GlassSettings::Load();
        self.applyRetries_ = 0;
        self.ApplyAll();
        return 1;
      case WM_TAP_ATTACH:
        Log(L"Attached to host pid %lu.", static_cast<DWORD>(wp));
        self.dormant_ = false;
        self.WatchHost(static_cast<DWORD>(wp));
        self.settings_ = GlassSettings::Load();
        self.applyRetries_ = 0;
        self.ApplyAll();
        return 1;
      case WM_TAP_DETACH:
        Log(L"Detach requested by the host.");
        self.Detach();
        return 1;
      case WM_TAP_UNLOAD:
        Log(L"Unload requested by the host.");
        self.Unload();
        return 1;
      case WM_TAP_HOST_GONE:
        // Not if it was sent about an earlier Vitrail and a new one has attached since.
        if (!self.hostProcess_ || WaitForSingleObject(self.hostProcess_, 0) != WAIT_OBJECT_0) return 0;
        Log(L"The host process exited without restoring the taskbar.");
        self.Detach();
        return 0;
    }
  } catch (...) {
    Log(L"Error 0x%08X handling message %u", static_cast<unsigned>(winrt::to_hresult()), msg);
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void Controller::WatchHost(DWORD pid) {
  if (hostWait_) {
    UnregisterWaitEx(hostWait_, INVALID_HANDLE_VALUE);
    hostWait_ = nullptr;
  }
  if (hostProcess_) {
    CloseHandle(hostProcess_);
    hostProcess_ = nullptr;
  }
  if (pid == 0) return;
  hostProcess_ = OpenProcess(SYNCHRONIZE, FALSE, pid);
  if (!hostProcess_ ||
      !RegisterWaitForSingleObject(&hostWait_, hostProcess_, OnHostExited, this, INFINITE, WT_EXECUTEONLYONCE)) {
    Log(L"Could not watch host process %lu (%lu).", pid, GetLastError());
  }
}

VOID CALLBACK Controller::OnHostExited(PVOID context, BOOLEAN) {
  auto* self = static_cast<Controller*>(context);
  if (self->hwnd_) PostMessageW(self->hwnd_, WM_TAP_HOST_GONE, 0, 0);
}

void Controller::DumpTree() {
  std::wstring out;
  int count = 0;
  for (const auto& root : Roots()) {
    out += L"==== root " + std::wstring(winrt::get_class_name(root)) + L"\r\n";
    DumpElement(root, root, 0, out, count);
  }
  const std::wstring path = DataFile(L"tap-tree.txt");
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  const int bytes = WideCharToMultiByte(CP_UTF8, 0, out.c_str(), static_cast<int>(out.size()), nullptr, 0,
                                        nullptr, nullptr);
  std::string utf8(static_cast<size_t>(bytes), '\0');
  WideCharToMultiByte(CP_UTF8, 0, out.c_str(), static_cast<int>(out.size()), utf8.data(), bytes, nullptr, nullptr);
  DWORD written = 0;
  WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
  CloseHandle(file);
  Log(L"Dumped %d elements to tap-tree.txt.", count);
}

void Controller::Detach() {
  if (dormant_) return;
  dormant_ = true;
  KillTimer(hwnd_, kApplyRetryTimer);
  KillTimer(hwnd_, kSettleTimer);
  bar_.Restore();
  for (const auto& styler : stylers_) {
    try {
      styler->Restore();
    } catch (...) {
      Log(L"Restore error 0x%08X", static_cast<unsigned>(winrt::to_hresult()));
    }
  }
  WatchHost(0);
  Log(L"VitrailTap is dormant until Vitrail starts again.");
}

void Controller::Unload() {
  if (shuttingDown_) return;
  shuttingDown_ = true;

  bar_.Restore();
  for (const auto& styler : stylers_) {
    try {
      styler->Restore();
    } catch (...) {
      Log(L"Restore error 0x%08X", static_cast<unsigned>(winrt::to_hresult()));
    }
  }
  stylers_.clear();
  tracked_.clear();
  if (hostWait_) {
    UnregisterWaitEx(hostWait_, INVALID_HANDLE_VALUE);
    hostWait_ = nullptr;
  }
  if (hostProcess_) {
    CloseHandle(hostProcess_);
    hostProcess_ = nullptr;
  }
  if (hwnd_) {
    KillTimer(hwnd_, kApplyRetryTimer);
    KillTimer(hwnd_, kSettleTimer);
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    UnregisterClassW(kTapWindowClass, g_module);
  }
  // Unadvise and release on another thread, which then unloads this DLL.
  if (HANDLE thread = CreateThread(nullptr, 0, UnloadThread, this, 0, nullptr)) CloseHandle(thread);
}

DWORD WINAPI Controller::UnloadThread(LPVOID param) {
  auto* self = static_cast<Controller*>(param);
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (self->diagnostics_ && self->watcher_) {
    const HRESULT hr = self->diagnostics_.as<IVisualTreeService3>()->UnadviseVisualTreeChange(self->watcher_.get());
    Log(L"UnadviseVisualTreeChange: 0x%08X", static_cast<unsigned>(hr));
  }
  self->watcher_ = nullptr;
  self->diagnostics_ = nullptr;
  CoUninitialize();
  Log(L"VitrailTap unloading.");
  FreeLibraryAndExitThread(g_module, 0);
}

}  // namespace vitrail::tap
