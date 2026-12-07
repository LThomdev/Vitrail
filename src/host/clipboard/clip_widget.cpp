#include "clip_widget.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "../../shared/log.h"

namespace vitrail::clipboard {
namespace {

constexpr UINT WM_CLIP_CAPTURED = WM_APP + 110;
constexpr UINT_PTR kReadTimer = 1, kSaveTimer = 2, kPasteTimer = 3;
constexpr UINT kReadDelay = 150;  // ms: lets the app that copied finish, and skips the steps of a multi-part copy
constexpr UINT kSaveDelay = 1000;
constexpr int kHotkeyId = 1;
constexpr float kGap = 12.0f;  // DIPs to the tray, as for the other pills
constexpr float kGapToApps = 8.0f;
constexpr float kGapToMonitor = 8.0f;
constexpr float kLeftReserve = 160.0f;  // kept free for the Widgets button

UINT PngFormat() {
  static const UINT format = RegisterClipboardFormatW(L"PNG");
  return format;
}

HGLOBAL ToGlobal(const void* data, size_t size) {
  HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
  void* p = memory ? GlobalLock(memory) : nullptr;
  if (!p) {
    if (memory) GlobalFree(memory);
    return nullptr;
  }
  memcpy(p, data, size);
  GlobalUnlock(memory);
  return memory;
}

bool Offer(UINT format, HGLOBAL memory) {
  if (!memory) return false;
  if (SetClipboardData(format, memory)) return true;  // the clipboard owns it now
  GlobalFree(memory);
  return false;
}

bool Down(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }

// The desktop and the taskbar can be in front, but there is nothing to paste into.
bool CanPasteInto(HWND window) {
  if (!window || !IsWindow(window)) return false;
  wchar_t name[64] = {};
  GetClassNameW(window, name, 64);
  for (const wchar_t* shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"}) {
    if (wcscmp(name, shell) == 0) return false;
  }
  return true;
}

}  // namespace

ClipWidget::ClipWidget(const ClipboardSettings& settings, const GlassSettings& glass, const ui::TaskbarTracker& tracker)
    : settings_(settings), tracker_(tracker) {
  try {
    if (!store_.Open()) {
      Log(L"The clipboard history could not start: its folder can't be used.");
      return;
    }
    if (!pill_.Create() || !panel_.Create()) return;
    store_.SetLimits(settings.maxItems, settings.keepDays);
    store_.Prune();
    pill_.SetGlass(glass);
    panel_.SetGlass(glass);
    panel_.SetStore(&store_);
    capture_ = std::make_unique<Capture>(pill_.hwnd(), WM_CLIP_CAPTURED);
    pill_.onOtherMessage = [this](UINT msg, WPARAM wp, LPARAM lp) { return OnMessage(msg, wp, lp); };
    pill_.onClick = [this] { TogglePanel(); };
    panel_.onClosed = [this] {
      panelClosedAt_ = GetTickCount64();
      store_.ReleaseThumbnails();
    };
    panel_.onUse = [this](UINT64 id) { Use(id); };
    panel_.onRemove = [this](UINT64 id) {
      store_.Remove(id);
      Changed();
    };
    panel_.onPin = [this](UINT64 id, bool pinned) {
      if (!store_.SetPinned(id, pinned)) Log(L"Clipboard: %zu items are pinned, the most there can be.", ClipStore::kMaxPinned);
      Changed();
    };
    panel_.onClear = [this] {
      store_.Clear(false);
      Changed();
      Log(L"Clipboard: unpinned history deleted.");
    };
    if (store_.Dirty()) SetTimer(pill_.hwnd(), kSaveTimer, kSaveDelay, nullptr);  // Prune removed something
    listening_ = AddClipboardFormatListener(pill_.hwnd()) != FALSE;
    if (!listening_) Log(L"Clipboard: Windows refused the clipboard listener (%lu).", GetLastError());
    RegisterKey();
    ok_ = true;
    Log(L"Clipboard history started with %zu items.", store_.Items().size());
  } catch (...) {
    Log(L"The clipboard history could not start (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
  }
}

ClipWidget::~ClipWidget() {
  if (!pill_.hwnd()) return;
  panel_.Close();
  if (listening_) RemoveClipboardFormatListener(pill_.hwnd());
  if (hotkeyRegistered_) UnregisterHotKey(pill_.hwnd(), kHotkeyId);
  // An image Vitrail offered stays usable after it quits.
  if (!offered_.empty() && OpenClipboard(pill_.hwnd())) {
    if (GetClipboardOwner() == pill_.hwnd()) RenderImage();
    CloseClipboard();
  }
  store_.Save();
}

void ClipWidget::RegisterKey() {
  if (hotkeyRegistered_) UnregisterHotKey(pill_.hwnd(), kHotkeyId);
  hotkeyRegistered_ = false;
  if (settings_.hotkeyKey == 0) return;
  hotkeyRegistered_ = RegisterHotKey(pill_.hwnd(), kHotkeyId, settings_.hotkeyModifiers | MOD_NOREPEAT,
                                     settings_.hotkeyKey) != FALSE;
  Log(hotkeyRegistered_ ? L"Clipboard hotkey registered (modifiers %u, key %u)."
                        : L"Clipboard hotkey is used by another app (modifiers %u, key %u).",
      settings_.hotkeyModifiers, settings_.hotkeyKey);
}

void ClipWidget::ApplySettings(const ClipboardSettings& settings, const GlassSettings& glass) {
  const bool keyChanged =
      settings.hotkeyKey != settings_.hotkeyKey || settings.hotkeyModifiers != settings_.hotkeyModifiers;
  settings_ = settings;
  if (keyChanged) RegisterKey();
  store_.SetLimits(settings.maxItems, settings.keepDays);
  pill_.SetGlass(glass);
  panel_.SetGlass(glass);
  loggedNoRoom_ = false;
  Changed();
}

void ClipWidget::ClearAll() {
  store_.Clear(true);
  Changed();
  Log(L"Clipboard: the whole history deleted.");
}

// After any change to the history: show it, and save it once things are quiet.
void ClipWidget::Changed() {
  panel_.Refresh();
  if (store_.Dirty()) SetTimer(pill_.hwnd(), kSaveTimer, kSaveDelay, nullptr);
}

bool ClipWidget::OnMessage(UINT msg, WPARAM wp, LPARAM) {
  switch (msg) {
    case WM_CLIPBOARDUPDATE:
      // What Vitrail itself put there is already at the top of the list.
      if (GetClipboardOwner() != pill_.hwnd()) SetTimer(pill_.hwnd(), kReadTimer, kReadDelay, nullptr);
      return true;
    case WM_CLIP_CAPTURED:
      OnCaptured();
      return true;
    case WM_HOTKEY:
      TogglePanel();
      return true;
    case WM_RENDERFORMAT:
      if (wp == CF_DIB) RenderImage();
      return true;
    case WM_RENDERALLFORMATS:
      if (OpenClipboard(pill_.hwnd())) {
        if (GetClipboardOwner() == pill_.hwnd()) RenderImage();
        CloseClipboard();
      }
      return true;
    case WM_DESTROYCLIPBOARD:
      Bytes().swap(offered_);
      return true;
    case WM_TIMER:
      if (wp == kReadTimer) {
        KillTimer(pill_.hwnd(), kReadTimer);
        capture_->Start(store_.GetVault(), settings_.images);
      } else if (wp == kSaveTimer) {
        KillTimer(pill_.hwnd(), kSaveTimer);
        store_.Save();
      } else if (wp == kPasteTimer) {
        TryPaste();
      }
      return true;
  }
  return false;
}

// The log says what kind of thing was copied, never the content.
void ClipWidget::OnCaptured() {
  auto c = capture_->Take();
  if (!c) return;
  switch (c->what) {
    case Captured::What::Text:
      store_.AddText(std::move(c->text));
      break;
    case Captured::What::Image:
      store_.AddImage(c->id, c->hash, c->bytes, c->width, c->height);
      break;
    case Captured::What::Private:
      Log(L"Clipboard: not recorded, the app that copied it marked it as private.");
      return;
    case Captured::What::TooBig:
      Log(L"Clipboard: not recorded, too big.");
      return;
    case Captured::What::Failed:
      Log(L"Clipboard: a copy could not be read.");
      return;
    case Captured::What::Nothing:
      return;
  }
  Changed();
}

bool ClipWidget::PillRect(RECT& rect) const {
  if (!ok_ || !pill_.IsShown()) return false;
  rect = pill_.Bounds();
  return true;
}

int ClipWidget::SpaceNeeded() const {
  const auto& t = tracker_.Layout();
  if (!ok_ || !settings_.pill || !t.found) return 0;
  const float scale = pill_.Scale();
  const int inset = static_cast<int>(std::lround(pill_.Glass().inset * scale));
  return (t.taskbar.bottom - t.taskbar.top) - 2 * inset + static_cast<int>(std::lround(kGapToMonitor * scale));
}

void ClipWidget::Position(const RECT* monitor) {
  if (!ok_) return;
  const auto& t = tracker_.Layout();
  const bool show = settings_.pill && t.found && !t.hidden && !t.fullscreen;
  // Work out the place once even while it is hidden: the panel opens there.
  if (!show && (placed_ || !t.found)) {
    pill_.Show(false);
    return;
  }
  const float scale = pill_.Scale();
  const auto px = [scale](float dip) { return static_cast<int>(std::lround(dip * scale)); };
  const int inset = px(static_cast<float>(pill_.Glass().inset));
  const int padding = px(static_cast<float>(pill_.Glass().padding));
  const int size = (t.taskbar.bottom - t.taskbar.top) - 2 * inset;  // as wide as it is high

  int appsLeft = t.taskbar.left, appsRight = t.taskbar.left;
  if (t.startKnown && t.centered) {
    // The app buttons are centered, so their right edge mirrors the Start button's left edge.
    appsLeft = t.start.left - padding;
    appsRight = t.taskbar.left + t.taskbar.right - t.start.left + padding;
  }
  // Right slot: left of the monitor pill, or of the tray. Left slot: the same on the other side of the apps.
  const bool monitorRight = monitor && monitor->left >= appsRight;
  const int rightEnd = monitorRight ? monitor->left - px(kGapToMonitor)
                                    : (t.trayKnown ? t.tray.left - padding : t.taskbar.right) - px(kGap);
  const int leftEnd = monitor && !monitorRight ? monitor->left - px(kGapToMonitor) : appsLeft - px(kGapToApps);
  int x = 0;
  if (t.trayKnown && (!t.centered || rightEnd - size >= appsRight + px(kGapToApps))) {
    x = rightEnd - size;
  } else if (t.centered && t.startKnown && leftEnd - size >= t.taskbar.left + px(kLeftReserve)) {
    x = leftEnd - size;
  } else {
    if (!loggedNoRoom_) Log(L"Clipboard: no room on the taskbar for the pill right now; hidden until there is.");
    loggedNoRoom_ = true;
    pill_.Show(false);
    return;
  }
  loggedNoRoom_ = false;
  pill_.SetBounds(x, t.taskbar.top + inset, size, size, true);
  placed_ = true;
  if (!show) {
    pill_.Show(false);
    return;
  }
  const bool wasShown = pill_.IsShown();
  pill_.Show(true);
  if (!wasShown) pill_.Invalidate();
  // Stay above the taskbar, which Explorer raises whenever it is clicked or slides in.
  SetWindowPos(pill_.hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void ClipWidget::TogglePanel() {
  if (panel_.IsShown()) {
    panel_.Close();
    return;
  }
  // A click on the pill that just closed the panel (by taking focus away) should not reopen it.
  if (GetTickCount64() - panelClosedAt_ < 250) return;
  KillTimer(pill_.hwnd(), kPasteTimer);
  target_ = GetForegroundWindow();
  store_.Prune();
  if (store_.Dirty()) SetTimer(pill_.hwnd(), kSaveTimer, kSaveDelay, nullptr);
  const auto& t = tracker_.Layout();
  MONITORINFO info{sizeof(info)};
  GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
  const RECT screen = t.found ? t.monitor : info.rcMonitor;
  const float scale = panel_.Scale();
  const int gap = static_cast<int>(8 * scale);
  // Sit above where the taskbar is when shown, even while auto-hide has it away.
  const int bottom = screen.bottom - (t.found ? t.taskbar.bottom - t.taskbar.top : 0) - gap;
  const int width = static_cast<int>(std::ceil(ClipPanel::kWidth * scale));
  const int height = std::min(static_cast<int>(std::ceil(panel_.DesiredHeight() * scale)),
                              bottom - static_cast<int>(screen.top) - gap);
  // Over the pill; where it was last if it is hidden, and at the right if it was never shown.
  const RECT pill = pill_.Bounds();
  const int centre = pill.right - pill.left > 1 ? (pill.left + pill.right) / 2 : static_cast<int>(screen.right);
  const int x = std::clamp(centre - width / 2, static_cast<int>(screen.left) + gap,
                           static_cast<int>(screen.right) - gap - width);
  panel_.SetOrigin(centre);
  panel_.Open(x, bottom - height, width, height);
}

void ClipWidget::Use(UINT64 id) {
  const Clip* clip = store_.Find(id);
  if (!clip) return;
  if (!PutOnClipboard(*clip)) {
    Log(L"Clipboard: the item could not be put on the clipboard (%lu).", GetLastError());
    return;  // the panel stays open, so it is clear that nothing happened
  }
  store_.Touch(id);
  panel_.Close();
  Changed();
  if (!CanPasteInto(target_)) return;
  SetForegroundWindow(target_);
  if (!settings_.pasteOnClick) return;
  pasteTries_ = 0;
  SetTimer(pill_.hwnd(), kPasteTimer, 30, nullptr);
}

// Sends Ctrl+V once the window is back in front and no key is held that would turn it into another
// shortcut. Gives up after a second; the item is on the clipboard either way.
void ClipWidget::TryPaste() {
  const bool held = Down(VK_CONTROL) || Down(VK_MENU) || Down(VK_SHIFT) || Down(VK_LWIN) || Down(VK_RWIN) ||
                    Down(VK_RETURN) || Down('V');
  // The first tick always waits: the window needs a moment to give its text box the focus again.
  if (++pasteTries_ < 2 || GetForegroundWindow() != target_ || held) {
    if (pasteTries_ > 33) KillTimer(pill_.hwnd(), kPasteTimer);
    return;
  }
  KillTimer(pill_.hwnd(), kPasteTimer);
  INPUT keys[4]{};
  for (auto& key : keys) key.type = INPUT_KEYBOARD;
  keys[0].ki.wVk = keys[3].ki.wVk = VK_CONTROL;
  keys[1].ki.wVk = keys[2].ki.wVk = 'V';
  keys[2].ki.dwFlags = keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
  for (auto& key : keys) key.ki.wScan = static_cast<WORD>(MapVirtualKeyW(key.ki.wVk, MAPVK_VK_TO_VSC));
  SendInput(4, keys, sizeof(INPUT));
}

bool ClipWidget::PutOnClipboard(const Clip& clip) {
  std::wstring text;
  Bytes png;
  const bool image = clip.kind == Clip::Kind::Image;
  if (!(image ? store_.ReadImage(clip, png) : store_.ReadText(clip, text))) return false;
  bool open = false;
  for (int i = 0; i < 10 && !open; ++i) {
    open = OpenClipboard(pill_.hwnd()) != FALSE;
    if (!open) Sleep(15);
  }
  if (!open) return false;
  EmptyClipboard();  // also drops what offered_ held
  bool ok = false;
  if (image) {
    ok = Offer(PngFormat(), ToGlobal(png.data(), png.size()));
    if (ok) {
      // A plain bitmap is large (25 MB for a 4K screenshot), so it is only made if an app asks for it.
      offered_ = std::move(png);
      SetClipboardData(CF_DIB, nullptr);
    }
  } else {
    ok = Offer(CF_UNICODETEXT, ToGlobal(text.c_str(), (text.size() + 1) * sizeof(wchar_t)));
  }
  CloseClipboard();
  return ok;
}

void ClipWidget::RenderImage() {
  // Windows keeps the bitmap from here on and doesn't ask again, so the PNG isn't needed any more.
  if (!offered_.empty() && Offer(CF_DIB, ImageToDib(offered_))) Bytes().swap(offered_);
}

}  // namespace vitrail::clipboard
