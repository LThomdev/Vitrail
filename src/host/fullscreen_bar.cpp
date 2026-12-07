#include "fullscreen_bar.h"

#include <shellapi.h>

#include "../shared/log.h"

namespace vitrail {
namespace {

constexpr wchar_t kEdgeClass[] = L"Vitrail.Edge";
constexpr UINT_PTR kDwellTimer = 1, kWatchTimer = 2;
constexpr UINT kDwell = 100;       // ms the pointer has to stay on the edge
constexpr UINT kWatch = 100;       // ms between looks while the taskbar is up
constexpr ULONGLONG kLeave = 500;  // ms after the pointer left until a taskbar that doesn't auto-hide goes
constexpr ULONGLONG kSlideIn = 1500;  // ms an auto-hiding taskbar gets to appear

bool ButtonDown() {
  for (int key : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON}) {
    if (GetAsyncKeyState(key) & 0x8000) return true;
  }
  return false;
}

// Games that steer with the mouse hide the pointer, and it can still end up at the edge.
bool PointerVisible() {
  CURSORINFO info{sizeof(info)};
  return !GetCursorInfo(&info) || ((info.flags & CURSOR_SHOWING) && info.hCursor);
}

}  // namespace

FullscreenBar::FullscreenBar(ui::TaskbarTracker& tracker, std::function<void(BarOverFullscreen)> raise,
                             std::function<void()> changed)
    : tracker_(tracker), raise_(std::move(raise)), changed_(std::move(changed)) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kEdgeClass;  // no cursor: the app's stays
  RegisterClassExW(&wc);
  edge_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, kEdgeClass,
                          L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (edge_) SetWindowLongPtrW(edge_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  else Log(L"Full-screen bar: the edge window could not be created (%lu).", GetLastError());
}

FullscreenBar::~FullscreenBar() {
  if (raised_) raise_(BarOverFullscreen::Off);
  if (edge_) {
    SetWindowLongPtrW(edge_, GWLP_USERDATA, 0);
    DestroyWindow(edge_);
  }
}

void FullscreenBar::SetMode(BarOverFullscreen mode) {
  if (mode == mode_) return;
  if (raised_) Lower();
  mode_ = mode;
  Update();
}

void FullscreenBar::Update() {
  if (!edge_) return;
  if (mode_ == BarOverFullscreen::Off || !tracker_.FullscreenHere()) {
    ShowEdge(false);
    if (raised_) Lower();
    return;
  }
  if (!raised_) ShowEdge(true);
}

void FullscreenBar::ShowEdge(bool show) {
  if (show) {
    const RECT& screen = tracker_.Layout().monitor;
    SetWindowPos(edge_, HWND_TOPMOST, screen.left, screen.bottom - 1, screen.right - screen.left, 1,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
  } else if (edgeShown_) {
    ShowWindow(edge_, SW_HIDE);
    KillTimer(edge_, kDwellTimer);
    dwelling_ = false;
  }
  edgeShown_ = show;
}

void FullscreenBar::OnDwell() {
  POINT p{};
  const RECT& screen = tracker_.Layout().monitor;
  const bool there = GetCursorPos(&p) && p.y >= screen.bottom - 1 && p.x >= screen.left && p.x < screen.right;
  if (there && ButtonDown()) return;  // dragging something: look again when the button is up
  KillTimer(edge_, kDwellTimer);
  dwelling_ = false;
  if (there && PointerVisible()) Raise();
}

void FullscreenBar::Raise() {
  raised_ = true;
  cameUp_ = false;
  raisedAt_ = lastUsed_ = GetTickCount64();
  APPBARDATA data{sizeof(data)};
  autoHide_ = (SHAppBarMessage(ABM_GETSTATE, &data) & ABS_AUTOHIDE) != 0;
  ShowEdge(false);  // the taskbar needs the pointer now
  raise_(mode_);
  SetTimer(edge_, kWatchTimer, kWatch, nullptr);
  tracker_.SetRaised(mode_);
  changed_();
}

void FullscreenBar::Lower() {
  raised_ = false;
  KillTimer(edge_, kWatchTimer);
  raise_(BarOverFullscreen::Off);
  tracker_.SetRaised(BarOverFullscreen::Off);
  Update();
  changed_();
}

void FullscreenBar::OnWatch() {
  const ULONGLONG now = GetTickCount64();
  if (autoHide_) {
    // Explorer slides it in and out by itself, and keeps it up for its menus and previews.
    if (!tracker_.Layout().hidden) cameUp_ = true;
    else if (cameUp_ || now - raisedAt_ > kSlideIn) Lower();
    return;
  }
  if (PointerUsesBar() || tracker_.ShellInFront()) lastUsed_ = now;
  else if (now - lastUsed_ > kLeave) Lower();
}

// On the taskbar, or on something that belongs to it (window previews, menus, enlarged icons).
bool FullscreenBar::PointerUsesBar() const {
  POINT p{};
  if (!GetCursorPos(&p)) return false;
  if (PtInRect(&tracker_.Layout().taskbar, p)) return true;
  DWORD bar = 0, under = 0;
  GetWindowThreadProcessId(tracker_.Taskbar(), &bar);
  GetWindowThreadProcessId(WindowFromPoint(p), &under);
  return bar != 0 && bar == under;
}

LRESULT CALLBACK FullscreenBar::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  auto* self = reinterpret_cast<FullscreenBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
  switch (msg) {
    case WM_MOUSEMOVE:
      if (!self->dwelling_) self->dwelling_ = SetTimer(hwnd, kDwellTimer, kDwell, nullptr) != 0;
      return 0;
    case WM_TIMER:
      if (wp == kDwellTimer) self->OnDwell();
      else if (wp == kWatchTimer) self->OnWatch();
      return 0;
    case WM_SETCURSOR:
      return TRUE;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace vitrail
