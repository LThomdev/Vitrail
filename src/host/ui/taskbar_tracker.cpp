#include "taskbar_tracker.h"

#include <shellapi.h>

#include <algorithm>

#include "../../shared/log.h"

namespace vitrail::ui {
namespace {

TaskbarTracker* g_tracker = nullptr;
constexpr UINT WM_APPBAR_CALLBACK = WM_APP + 60;
constexpr wchar_t kAppBarClass[] = L"Vitrail.AppBar";
constexpr UINT_PTR kCheckTimer = 1;

bool SameRect(const RECT& a, const RECT& b) {
  return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

bool IsDesktopWindow(HWND hwnd) {
  wchar_t cls[32] = {};
  GetClassNameW(hwnd, cls, 32);
  return wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0;
}

}  // namespace

TaskbarTracker::TaskbarTracker(std::function<void()> onChange) : onChange_(std::move(onChange)) {
  g_tracker = this;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = AppBarWndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kAppBarClass;
  RegisterClassExW(&wc);
  // An app bar needs a top-level window. It is never shown and reserves no screen space.
  appBar_ = CreateWindowExW(WS_EX_TOOLWINDOW, kAppBarClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
  foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnWinEvent, 0, 0,
                                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
  Reattach();
}

TaskbarTracker::~TaskbarTracker() {
  Unhook();
  if (foregroundHook_) UnhookWinEvent(foregroundHook_);
  if (appBar_) {
    if (appBarRegistered_) {
      APPBARDATA abd{sizeof(abd), appBar_};
      SHAppBarMessage(ABM_REMOVE, &abd);
    }
    DestroyWindow(appBar_);
  }
  g_tracker = nullptr;
}

void TaskbarTracker::Unhook() {
  if (locationHook_) UnhookWinEvent(locationHook_);
  locationHook_ = nullptr;
}

void TaskbarTracker::Reattach() {
  Unhook();
  taskbar_ = FindWindowW(L"Shell_TrayWnd", nullptr);
  trayWnd_ = taskbar_ ? FindWindowExW(taskbar_, nullptr, L"TrayNotifyWnd", nullptr) : nullptr;
  startWnd_ = taskbar_ ? FindWindowExW(taskbar_, nullptr, L"Start", nullptr) : nullptr;
  if (taskbar_) {
    DWORD pid = 0;
    const DWORD thread = GetWindowThreadProcessId(taskbar_, &pid);
    // Only events from the taskbar's own thread: its windows moving.
    locationHook_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, OnWinEvent, pid,
                                    thread, WINEVENT_OUTOFCONTEXT);
  }
  if (appBar_) {
    APPBARDATA abd{sizeof(abd), appBar_};
    if (appBarRegistered_) SHAppBarMessage(ABM_REMOVE, &abd);  // the old Explorer's registration
    abd.uCallbackMessage = WM_APPBAR_CALLBACK;
    appBarRegistered_ = SHAppBarMessage(ABM_NEW, &abd) != FALSE;
  }
  fullscreenApp_ = ForegroundIsFullscreen();
  layout_ = {};
  Update();
}

void CALLBACK TaskbarTracker::OnWinEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG, DWORD, DWORD) {
  TaskbarTracker* self = g_tracker;
  if (!self) return;
  if (event == EVENT_SYSTEM_FOREGROUND) {
    self->fullscreenApp_ = self->ForegroundIsFullscreen();
    self->Update();
    self->CheckAgainLater();
    // Explorer raises the taskbar when it gets focus; let the widget raise itself above it again.
    if (hwnd == self->taskbar_ && self->onChange_) self->onChange_();
    return;
  }
  if (idObject != OBJID_WINDOW) return;
  // While the tray or Start window is not found yet, any taskbar window moving may be it appearing.
  if (hwnd == self->taskbar_ || hwnd == self->trayWnd_ || hwnd == self->startWnd_ || !self->trayWnd_ ||
      !self->startWnd_)
    self->Update();
}

LRESULT CALLBACK TaskbarTracker::AppBarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_APPBAR_CALLBACK && wp == ABN_FULLSCREENAPP && g_tracker) {
    // Windows also reports the desktop itself as "full screen" after Win+D, so check what is in front.
    g_tracker->fullscreenApp_ =
        (lp != 0 || g_tracker->raised_ != BarOverFullscreen::Off) && g_tracker->ForegroundIsFullscreen();
    g_tracker->Update();
    g_tracker->CheckAgainLater();
    return 0;
  }
  if (msg == WM_TIMER && wp == kCheckTimer && g_tracker) {
    if (g_tracker->checks_++ == 0) SetTimer(hwnd, kCheckTimer, 1500, nullptr);
    else KillTimer(hwnd, kCheckTimer);
    g_tracker->fullscreenApp_ = g_tracker->ForegroundIsFullscreen();
    g_tracker->Update();
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

// An app can take the focus first and fill the screen a moment later, and Windows' own message can come
// before either. So look again after half a second and after two seconds.
void TaskbarTracker::CheckAgainLater() {
  checks_ = 0;
  if (appBar_) SetTimer(appBar_, kCheckTimer, 500, nullptr);
}

void TaskbarTracker::SetRaised(BarOverFullscreen raised) {
  if (raised == raised_) return;
  raised_ = raised;
  fullscreenApp_ = ForegroundIsFullscreen();
  Update();
}

bool TaskbarTracker::ShellInFront() const {
  HWND fg = GetForegroundWindow();
  if (!fg || fg == taskbar_) return true;  // none: the focus is on its way somewhere
  if (IsDesktopWindow(fg)) return false;
  wchar_t cls[64] = {};
  GetClassNameW(fg, cls, 64);
  if (wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0) return true;  // Start, Search and other flyouts
  DWORD shell = 0, pid = 0;
  GetWindowThreadProcessId(taskbar_, &shell);
  GetWindowThreadProcessId(fg, &pid);
  if (pid == GetCurrentProcessId()) return true;
  return pid == shell && wcscmp(cls, L"CabinetWClass") != 0;  // not a folder window
}

bool TaskbarTracker::ForegroundIsFullscreen() {
  HWND fg = GetForegroundWindow();
  if (raised_ != BarOverFullscreen::Off && ShellInFront()) return fullscreenApp_;
  if (!fg || fg == taskbar_ || IsDesktopWindow(fg)) return false;
  DWORD pid = 0;
  GetWindowThreadProcessId(fg, &pid);
  if (pid == GetCurrentProcessId()) return false;
  RECT rc{};
  if (!GetWindowRect(fg, &rc)) return false;
  MONITORINFO mi{sizeof(mi)};
  if (!GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi)) return false;
  // Covers the whole monitor and has no caption: a full-screen game, video or slideshow.
  const LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
  fullscreenHere_ = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) == MonitorFromWindow(taskbar_, MONITOR_DEFAULTTOPRIMARY);
  return rc.left <= mi.rcMonitor.left && rc.top <= mi.rcMonitor.top && rc.right >= mi.rcMonitor.right &&
         rc.bottom >= mi.rcMonitor.bottom && (style & WS_CAPTION) != WS_CAPTION;
}

void TaskbarTracker::Update() {
  TaskbarLayout next;
  if (taskbar_ && IsWindow(taskbar_) && GetWindowRect(taskbar_, &next.taskbar)) {
    // Right after Explorer starts, the taskbar exists before its tray and Start children do: look
    // them up again until they appear (their creation moves the taskbar's windows, so we get here).
    if (!trayWnd_ || !IsWindow(trayWnd_)) trayWnd_ = FindWindowExW(taskbar_, nullptr, L"TrayNotifyWnd", nullptr);
    if (!startWnd_ || !IsWindow(startWnd_)) startWnd_ = FindWindowExW(taskbar_, nullptr, L"Start", nullptr);
    next.found = true;
    next.trayKnown = trayWnd_ && GetWindowRect(trayWnd_, &next.tray) && next.tray.right > next.tray.left;
    next.startKnown = startWnd_ && GetWindowRect(startWnd_, &next.start) && next.start.right > next.start.left;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(taskbar_, MONITOR_DEFAULTTOPRIMARY), &mi);
    next.monitor = mi.rcMonitor;
    const LONG height = next.taskbar.bottom - next.taskbar.top;
    const LONG visible = std::min(next.taskbar.bottom, next.monitor.bottom) - std::max(next.taskbar.top, next.monitor.top);
    next.hidden = !IsWindowVisible(taskbar_) || visible < height / 2;
    // Centered app buttons start well away from the left edge (the widgets button sits there).
    next.centered = next.startKnown && (next.start.left - next.taskbar.left) > (next.taskbar.right - next.taskbar.left) / 5;
  }
  // An app that is full screen on another display leaves this taskbar, and so the pills, alone.
  const bool here = FullscreenHere();
  next.fullscreen = here && raised_ != BarOverFullscreen::Whole;
  const bool changed = next.found != layout_.found || here != reportedHere_ || !SameRect(next.taskbar, layout_.taskbar) ||
                       !SameRect(next.tray, layout_.tray) || !SameRect(next.start, layout_.start) ||
                       next.hidden != layout_.hidden || next.fullscreen != layout_.fullscreen;
  layout_ = next;
  reportedHere_ = here;
  if (changed && onChange_) onChange_();
}

}  // namespace vitrail::ui
