#include "bar_window.h"

#include <commctrl.h>

#include "../shared/log.h"

namespace vitrail::tap {
namespace {

constexpr UINT_PTR kSubclassId = 0x5654;
constexpr UINT kOrderOnly = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;

bool SameRects(const std::vector<RECT>& a, const std::vector<RECT>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (!EqualRect(&a[i], &b[i])) return false;
  }
  return true;
}

bool IsTopmost(HWND hwnd) { return (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; }

}  // namespace

bool BarWindow::Find() {
  if (hwnd_ && IsWindow(hwnd_)) return true;
  hwnd_ = FindWindowW(L"Shell_TrayWnd", nullptr);
  regionSet_ = false;
  DWORD pid = 0;
  if (hwnd_ && (GetWindowThreadProcessId(hwnd_, &pid) != GetCurrentThreadId() || pid != GetCurrentProcessId())) {
    hwnd_ = nullptr;
  }
  return hwnd_ != nullptr;
}

void BarWindow::SetHole(size_t index, const RECT& hole) {
  if (index >= holes_.size() || EqualRect(&holes_[index], &hole)) return;
  holes_[index] = hole;
  UpdateRegion();
}

void BarWindow::SetAppsArea(const std::vector<RECT>& area) {
  if (SameRects(area, apps_)) return;
  apps_ = area;
  if (raised_ == BarOverFullscreen::Apps) UpdateRegion();
}

void BarWindow::UpdateRegion() {
  if (!Find()) return;
  HRGN region = nullptr;
  if (raised_ == BarOverFullscreen::Apps && !apps_.empty()) {
    // Plus the top two rows: they are what an auto-hidden taskbar leaves on the screen, and Explorer slides
    // it in when the pointer is on them. There is nothing to see in them.
    region = CreateRectRgn(0, 0, 32000, 2);
    for (const RECT& r : apps_) {
      HRGN part = CreateRectRgnIndirect(&r);
      CombineRgn(region, region, part, RGN_OR);
      DeleteObject(part);
    }
  } else {
    for (const RECT& r : holes_) {
      if (IsRectEmpty(&r)) continue;
      // Larger than any taskbar, so it needs no update when the taskbar is resized.
      if (!region) region = CreateRectRgn(-32000, -32000, 32000, 32000);
      HRGN hole = CreateRectRgnIndirect(&r);
      CombineRgn(region, region, hole, RGN_DIFF);
      DeleteObject(hole);
    }
  }
  if (!region && !regionSet_) return;
  regionSet_ = region != nullptr;
  if (!SetWindowRgn(hwnd_, region, TRUE) && region) DeleteObject(region);
}

// Explorer takes the taskbar out of the topmost windows while a full-screen app is in front. In its
// WM_WINDOWPOSCHANGING it turns down requests to put it back, and requests to take it out when it doesn't
// think that such an app is in front. The subclass has the last word there.
void BarWindow::Raise(BarOverFullscreen mode) {
  if (mode == raised_ || !Find()) return;
  const BarOverFullscreen before = raised_;
  raised_ = mode;
  if (before == BarOverFullscreen::Off) {
    place_ = HWND_TOPMOST;
    fullscreen_ = GetForegroundWindow();
    if (!SetWindowSubclass(hwnd_, SubclassProc, kSubclassId, reinterpret_cast<DWORD_PTR>(this))) {
      raised_ = BarOverFullscreen::Off;
      return;
    }
    UpdateRegion();
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, kOrderOnly);
  } else if (mode == BarOverFullscreen::Off) {
    // Back behind the full-screen app, unless the user has gone to another one: then the taskbar stays on
    // top, as usual.
    if (FullscreenStillThere()) {
      place_ = IsTopmost(fullscreen_) ? HWND_NOTOPMOST : fullscreen_;
      SetWindowPos(hwnd_, place_, 0, 0, 0, 0, kOrderOnly);
      if (IsTopmost(hwnd_)) Log(L"The taskbar could not be put back behind the full-screen app.");
    }
    RemoveWindowSubclass(hwnd_, SubclassProc, kSubclassId);
    UpdateRegion();
  } else {
    UpdateRegion();
  }
  Log(L"Taskbar over the full-screen app: %s.", mode == BarOverFullscreen::Off    ? L"off"
                                                : mode == BarOverFullscreen::Apps ? L"app buttons"
                                                                                  : L"all of it");
}

bool BarWindow::FullscreenStillThere() const {
  RECT window{};
  MONITORINFO info{sizeof(info)};
  if (!fullscreen_ || fullscreen_ == hwnd_ || !IsWindowVisible(fullscreen_) || IsIconic(fullscreen_) ||
      !GetWindowRect(fullscreen_, &window) ||
      !GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY), &info) ||
      (GetWindowLongPtrW(fullscreen_, GWL_STYLE) & WS_CAPTION) == WS_CAPTION || window.left > info.rcMonitor.left ||
      window.top > info.rcMonitor.top || window.right < info.rcMonitor.right || window.bottom < info.rcMonitor.bottom) {
    return false;
  }
  // The focus can also be on the taskbar, Start or one of Vitrail's panels, over the app.
  HWND front = GetForegroundWindow();
  if (!front || front == fullscreen_ || front == hwnd_) return true;
  wchar_t cls[64] = {};
  GetClassNameW(front, cls, 64);
  if (wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 || wcscmp(cls, L"Vitrail.Glass") == 0) return true;
  DWORD pid = 0;
  GetWindowThreadProcessId(front, &pid);
  return pid == GetCurrentProcessId() && wcscmp(cls, L"CabinetWClass") != 0 && wcscmp(cls, L"Progman") != 0 &&
         wcscmp(cls, L"WorkerW") != 0;
}

void BarWindow::Restore() {
  Raise(BarOverFullscreen::Off);
  holes_ = {};
  if (hwnd_ && IsWindow(hwnd_) && regionSet_) SetWindowRgn(hwnd_, nullptr, TRUE);
  regionSet_ = false;
}

LRESULT CALLBACK BarWindow::SubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
  if (msg == WM_NCDESTROY) {
    RemoveWindowSubclass(hwnd, SubclassProc, id);
    auto* self = reinterpret_cast<BarWindow*>(ref);
    self->raised_ = BarOverFullscreen::Off;
    self->hwnd_ = nullptr;
  }
  const LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
  if (msg == WM_WINDOWPOSCHANGING) {
    auto* pos = reinterpret_cast<WINDOWPOS*>(lp);
    const HWND place = reinterpret_cast<BarWindow*>(ref)->place_;
    if (!(pos->flags & SWP_NOZORDER) || !IsTopmost(hwnd)) {
      pos->hwndInsertAfter = place;
      pos->flags &= ~SWP_NOZORDER;
    }
  }
  return result;
}

}  // namespace vitrail::tap
