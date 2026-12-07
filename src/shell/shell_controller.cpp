#include "shell_controller.h"

#include <algorithm>
#include <cwchar>
#include <string>

#include "../shared/log.h"
#include "../shared/protocol.h"

namespace vitrail::shell {
namespace {

constexpr UINT WM_SHELL_HOST_GONE = WM_APP + 40;  // posted by the host-exit wait callback
constexpr UINT_PTR kCheckTimer = 1;

enum class Part { None, Start, QuickSettings };

Part ThisProcess() {
  static const Part part = [] {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    if (_wcsicmp(name, L"StartMenuExperienceHost.exe") == 0) return Part::Start;
    if (_wcsicmp(name, L"ShellHost.exe") == 0) return Part::QuickSettings;
    return Part::None;
  }();
  return part;
}

const wchar_t* PartName() {
  switch (ThisProcess()) {
    case Part::Start: return L"Start";
    case Part::QuickSettings: return L"Quick Settings";
    default: return L"unknown process";
  }
}

// The panels Windows draws with acrylic: Start's main panel and its side companion (both
// #AcrylicBorder), Quick Settings' tiles (#ControlCenterRegion) and its media controls
// (#MediaTransportControlsRegion).
bool KnownPanelName(const winrt::hstring& name) {
  return name == L"AcrylicBorder" || name == L"ControlCenterRegion" || name == L"MediaTransportControlsRegion";
}

wuxm::Brush BackgroundOf(const wux::DependencyObject& node) {
  if (const auto border = node.try_as<wuxc::Border>()) return border.Background();
  if (const auto panel = node.try_as<wuxc::Panel>()) return panel.Background();
  return nullptr;
}

wux::DependencyObject RootOf(wux::DependencyObject node) {
  wux::DependencyObject root = node;
  while (node) {
    root = node;
    node = wuxm::VisualTreeHelper::GetParent(node);
  }
  return root;
}

SRWLOCK g_lock = SRWLOCK_INIT;
struct SeenThread {
  DWORD id;
  ULONGLONG tried;  // when the hook last looked at it
  bool done;        // it has, or had, its ThreadController
};
std::vector<SeenThread> g_seenThreads;
LONG g_controllers = 0;            // live ThreadControllers in this process
volatile bool g_unloading = false;
bool g_classRegistered = false;

DWORD WINAPI UnloadThread(LPVOID) {
  // Let XAML finish releasing the event handlers that were just revoked, then drop the reference
  // OnHookCall took, which unloads the DLL.
  Sleep(500);
  Log(L"VitrailShell unloading from %s.", PartName());
  FreeLibraryAndExitThread(g_module, 0);
}

}  // namespace

void OnHookCall() {
  static LONG loaded = 0;
  if (InterlockedExchange(&loaded, 1) == 0) {
    // Keep the DLL loaded after the host removes its hook. Unload() releases this reference.
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(g_module, path, MAX_PATH);
    LoadLibraryW(path);
    Log(L"Loaded into %s (pid %lu).", PartName(), GetCurrentProcessId());
  }
  if (ThisProcess() == Part::None) return;
  const DWORD thread = GetCurrentThreadId();
  const ULONGLONG now = GetTickCount64();
  const auto isThis = [thread](const SeenThread& t) { return t.id == thread; };
  // The process may have just started and its XAML may come a moment later, so look again now and then.
  AcquireSRWLockExclusive(&g_lock);
  auto it = std::find_if(g_seenThreads.begin(), g_seenThreads.end(), isThis);
  const bool look = it == g_seenThreads.end() || (!it->done && now - it->tried >= 200);
  if (it == g_seenThreads.end()) g_seenThreads.push_back({thread, now, false});
  else if (look) it->tried = now;
  ReleaseSRWLockExclusive(&g_lock);
  if (!look || !ThreadController::CreateForThisThread()) return;
  AcquireSRWLockExclusive(&g_lock);
  it = std::find_if(g_seenThreads.begin(), g_seenThreads.end(), isThis);
  if (it != g_seenThreads.end()) it->done = true;
  ReleaseSRWLockExclusive(&g_lock);
}

bool ThreadController::CreateForThisThread() {
  if (g_unloading) return false;
  try {
    if (!wux::Window::Current()) return false;  // not a XAML thread
  } catch (...) {
    return false;  // no XAML (or no apartment) on this thread
  }
  if (!g_classRegistered) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = g_module;
    wc.lpszClassName = kShellWindowClass;
    g_classRegistered = RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  }
  auto* self = new ThreadController();
  self->hwnd_ = CreateWindowExW(0, kShellWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_module, self);
  if (!self->hwnd_) {
    Log(L"Could not create the control window on thread %lu (%lu).", GetCurrentThreadId(), GetLastError());
    delete self;
    return false;
  }
  InterlockedIncrement(&g_controllers);
  Log(L"Ready on %s's XAML thread %lu, waiting for Vitrail.", PartName(), GetCurrentThreadId());
  return true;
}

ThreadController::~ThreadController() {
  WatchHost(0);
  if (hwnd_) {
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    DestroyWindow(hwnd_);
  }
}

LRESULT CALLBACK ThreadController::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* created = static_cast<ThreadController*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    created->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
  }
  auto* self = reinterpret_cast<ThreadController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
  try {
    return self->Handle(msg, wp, lp);
  } catch (...) {
    Log(L"Error 0x%08X handling message %u in %s.", static_cast<unsigned>(winrt::to_hresult()), msg, PartName());
    return 0;
  }
}

LRESULT ThreadController::Handle(UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_TAP_ATTACH:
      Attach(static_cast<DWORD>(wp));
      return 1;
    case WM_TAP_RELOAD:
      if (attached_) Attach(0);
      return 1;
    case WM_TAP_DETACH:
      Log(L"Detach requested by the host (%s).", PartName());
      Detach();
      return 1;
    case WM_TAP_UNLOAD:
      Log(L"Unload requested by the host (%s).", PartName());
      Unload();  // deletes this
      return 1;
    case WM_SHELL_HOST_GONE:
      // Not if it was sent about an earlier Vitrail and a new one has attached since.
      if (!hostProcess_ || WaitForSingleObject(hostProcess_, 0) != WAIT_OBJECT_0) return 0;
      Log(L"Vitrail exited without restoring %s. Restoring it.", PartName());
      Detach();
      return 0;
    case WM_TIMER:
      if (wp == kCheckTimer) {
        KillTimer(hwnd_, kCheckTimer);
        Check();
      }
      return 0;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

bool ThreadController::Enabled() const {
  switch (ThisProcess()) {
    case Part::Start: return settings_.startGlass;
    case Part::QuickSettings: return settings_.quickSettingsGlass;
    default: return false;
  }
}

// hostPid 0: keep following the same host (a settings reload).
void ThreadController::Attach(DWORD hostPid) {
  if (hostPid) {
    WatchHost(hostPid);
    if (!attached_) Log(L"Attached to Vitrail (pid %lu) in %s.", hostPid, PartName());
  }
  attached_ = true;
  settings_ = GlassSettings::Load();
  Log(L"%s settings: blur %d (amount %d), tint #%08X, radius %d, outline %d.", PartName(),
      static_cast<int>(settings_.blur), settings_.blurAmount, settings_.tint, settings_.cornerRadius,
      settings_.outlineWidth);
  if (!Enabled()) {
    if (!layers_.empty()) Log(L"Glass on %s is turned off. Restoring it.", PartName());
    Unsubscribe();
    layers_.clear();  // restores each panel
    return;
  }
  Subscribe();
  for (const auto& layer : layers_) layer->Apply(settings_);
  Scan();
}

void ThreadController::Detach() {
  attached_ = false;
  KillTimer(hwnd_, kCheckTimer);
  Unsubscribe();
  layers_.clear();
  WatchHost(0);
}

void ThreadController::Unload() {
  Detach();
  roots_.clear();
  const bool last = InterlockedDecrement(&g_controllers) == 0;
  delete this;
  if (last) {
    g_unloading = true;
    if (HANDLE thread = CreateThread(nullptr, 0, UnloadThread, nullptr, 0, nullptr)) CloseHandle(thread);
  }
}

void ThreadController::WatchHost(DWORD pid) {
  if (hostWait_) {
    UnregisterWaitEx(hostWait_, INVALID_HANDLE_VALUE);
    hostWait_ = nullptr;
  }
  if (hostProcess_) {
    CloseHandle(hostProcess_);
    hostProcess_ = nullptr;
  }
  if (!pid) return;
  hostProcess_ = OpenProcess(SYNCHRONIZE, FALSE, pid);
  if (!hostProcess_ ||
      !RegisterWaitForSingleObject(&hostWait_, hostProcess_, OnHostExited, this, INFINITE, WT_EXECUTEONLYONCE)) {
    Log(L"Could not watch Vitrail (pid %lu) from %s (%lu).", pid, PartName(), GetLastError());
  }
}

VOID CALLBACK ThreadController::OnHostExited(PVOID context, BOOLEAN) {
  auto* self = static_cast<ThreadController*>(context);
  if (self->hwnd_) PostMessageW(self->hwnd_, WM_SHELL_HOST_GONE, 0, 0);
}

void ThreadController::Subscribe() {
  if (gotFocusToken_) return;
  // Quick Settings is a XAML island: its tree can't be reached from the window, but focus moves
  // into it each time it opens, and that hands over an element to climb from.
  gotFocusToken_ = wuxi::FocusManager::GotFocus([this](const auto&, const wuxi::FocusManagerGotFocusEventArgs& args) {
    if (!attached_) return;
    try {
      const auto root = RootOf(args.NewFocusedElement().try_as<wux::DependencyObject>());
      const auto ui = root.try_as<wux::UIElement>();
      bool known = !ui;
      for (const auto& weak : roots_) known = known || weak.get() == ui;
      if (known) {
        Check();
      } else {
        AddRoot(root);
        Scan();
      }
    } catch (...) {
      Log(L"GotFocus error 0x%08X in %s.", static_cast<unsigned>(winrt::to_hresult()), PartName());
    }
  });
  if (const auto window = wux::Window::Current()) {
    activatedRevoker_ = window.Activated(winrt::auto_revoke, [this](auto&&, auto&&) { ScheduleCheck(50); });
    visibilityRevoker_ = window.VisibilityChanged(winrt::auto_revoke, [this](auto&&, auto&&) { ScheduleCheck(50); });
  }
}

void ThreadController::Unsubscribe() {
  if (gotFocusToken_) {
    wuxi::FocusManager::GotFocus(gotFocusToken_);
    gotFocusToken_ = {};
  }
  activatedRevoker_.revoke();
  visibilityRevoker_.revoke();
}

void ThreadController::AddRoot(const wux::DependencyObject& element) {
  const auto root = RootOf(element).try_as<wux::UIElement>();
  if (!root) return;
  roots_.erase(std::remove_if(roots_.begin(), roots_.end(), [](const auto& weak) { return !weak.get(); }),
               roots_.end());
  for (const auto& weak : roots_) {
    if (weak.get() == root) return;
  }
  roots_.push_back(winrt::make_weak(root));
}

void ThreadController::Scan() {
  if (!attached_ || !Enabled()) return;
  if (const auto window = wux::Window::Current()) {
    if (const auto content = window.Content()) AddRoot(content);
  }
  const size_t before = layers_.size();
  for (const auto& weak : roots_) {
    if (const auto root = weak.get()) ScanBelow(root, 0);
  }
  if (layers_.size() != before) {
    Log(L"Glass on %zu panel(s) in %s.", layers_.size(), PartName());
  }
}

void ThreadController::ScanBelow(const wux::DependencyObject& node, int depth) {
  if (!node || depth > 60) return;
  if (const auto fe = node.try_as<wux::FrameworkElement>()) {
    const auto background = BackgroundOf(node);
    if (background && background.try_as<wuxm::AcrylicBrush>()) {
      if (KnownPanelName(fe.Name())) {
        bool known = false;
        for (const auto& layer : layers_) known = known || layer->IsFor(fe);
        if (!known) {
          auto layer = std::make_unique<GlassLayer>(fe);
          if (layer->Apply(settings_)) {
            layer->OnUnloaded([this] { ScheduleCheck(500); });
            layers_.push_back(std::move(layer));
          }
        }
      } else if (!loggedUnknown_ && fe.ActualWidth() >= 100 && fe.ActualHeight() >= 100) {
        // Not styled: only panels known to be safe are. Logged so a new Windows build's panel shows up.
        loggedUnknown_ = true;
        Log(L"Unstyled acrylic panel in %s: %s #%s (%.0fx%.0f).", PartName(),
            std::wstring(winrt::get_class_name(fe)).c_str(), std::wstring(fe.Name()).c_str(), fe.ActualWidth(),
            fe.ActualHeight());
      }
    }
  }
  const int count = wuxm::VisualTreeHelper::GetChildrenCount(node);
  for (int i = 0; i < count; ++i) ScanBelow(wuxm::VisualTreeHelper::GetChild(node, i), depth + 1);
}

void ThreadController::ScheduleCheck(UINT delayMs) {
  if (hwnd_ && attached_) SetTimer(hwnd_, kCheckTimer, delayMs, nullptr);
}

void ThreadController::Check() {
  if (!attached_ || !Enabled()) return;
  const size_t before = layers_.size();
  layers_.erase(std::remove_if(layers_.begin(), layers_.end(), [](const auto& layer) { return !layer->Alive(); }),
                layers_.end());
  bool rebuilt = layers_.size() != before;
  for (const auto& layer : layers_) {
    if (!layer->Intact()) {
      layer->Apply(settings_);
      rebuilt = true;
    }
  }
  if (rebuilt || layers_.empty()) Scan();
}

}  // namespace vitrail::shell
