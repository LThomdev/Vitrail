#include "media_widget.h"

#include <algorithm>
#include <cmath>

#include "../../shared/log.h"
#include "../../shared/paths.h"

namespace vitrail::media {
namespace {

constexpr UINT WM_MEDIA_SESSIONS = WM_APP + 80;
constexpr float kGapToWidgets = 8.0f;     // DIPs between the Widgets pill and the media pill
constexpr float kGapToApps = 12.0f;       // DIPs between the media pill and the app buttons
constexpr float kWidgetsFallback = 160.0f;  // where the Widgets pill ends when the DLL can't say (DIPs)

constexpr char kSection[] =
    "\r\n[Media]\r\n"
    "; Media pill next to the Widgets button (cover art, playback controls, volume mixer):\r\n"
    "; 1 = shown while an app plays media, 0 = off\r\n"
    "Enabled=1\r\n";

}  // namespace

MediaSettings MediaSettings::Load() {
  MediaSettings s;
  s.enabled = GetPrivateProfileIntW(L"Media", L"Enabled", 1, DataFile(L"settings.ini").c_str()) != 0;
  return s;
}

void MediaSettings::WriteDefaultsIfMissing() {
  const std::wstring path = DataFile(L"settings.ini");
  wchar_t probe[8] = {};
  if (GetPrivateProfileSectionW(L"Media", probe, 8, path.c_str()) > 0) return;
  HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  DWORD written = 0;
  WriteFile(file, kSection, sizeof(kSection) - 1, &written, nullptr);
  CloseHandle(file);
}

MediaWidget::MediaWidget(const MediaSettings& settings, const GlassSettings& glass, const ui::TaskbarTracker& tracker)
    : settings_(settings), tracker_(tracker) {
  try {
    if (!pill_.Create() || !panel_.Create()) return;
    pill_.SetGlass(glass);
    panel_.SetGlass(glass);
    panel_.SetMixer(&mixer_);
    sessions_ = std::make_unique<MediaSessions>(pill_.hwnd(), WM_MEDIA_SESSIONS);
    sessions_->onChanged = [this] { OnChanged(); };
    pill_.onOtherMessage = [this](UINT msg, WPARAM wp, LPARAM lp) {
      if (msg == WM_MEDIA_SESSIONS && sessions_) sessions_->HandleMessage(wp, lp);
    };
    pill_.onOpen = [this] { TogglePanel(); };
    pill_.onPrevious = panel_.onPrevious = [this] { sessions_->Previous(); };
    pill_.onPlayPause = panel_.onPlayPause = [this] { sessions_->PlayPause(); };
    pill_.onNext = panel_.onNext = [this] { sessions_->Next(); };
    panel_.onSeek = [this](double seconds) { sessions_->Seek(seconds); };
    panel_.onSelect = [this](int index) { sessions_->Select(index); };
    panel_.onClosed = [this] {
      panelClosedAt_ = GetTickCount64();
      mixer_.Release();
    };
    panel_.onResize = [this] { PlacePanel(); };
    pill_.SetState(&sessions_->State());
    panel_.SetState(&sessions_->State());
    ok_ = true;
    Log(L"Media widget started.");
  } catch (...) {
    Log(L"The media widget could not start (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
  }
}

MediaWidget::~MediaWidget() {
  panel_.Close();
  sessions_.reset();
}

void MediaWidget::ApplySettings(const MediaSettings& settings, const GlassSettings& glass) {
  settings_ = settings;
  pill_.SetGlass(glass);
  panel_.SetGlass(glass);
  loggedNoRoom_ = false;
  Position(hasNeighbor_ ? &neighbor_ : nullptr);
}

void MediaWidget::SetWidgetsEdge(int pixels) {
  if (pixels == widgetsEdge_) return;
  widgetsEdge_ = pixels;
  Position(hasNeighbor_ ? &neighbor_ : nullptr);
}

void MediaWidget::OnChanged() {
  if (!sessions_) return;
  pill_.SetState(&sessions_->State());
  panel_.SetState(&sessions_->State());
  const bool present = sessions_->State().present;
  if (present == present_) return;  // the pill's size and place don't depend on what is playing
  present_ = present;
  if (!present) panel_.Close();
  Position(hasNeighbor_ ? &neighbor_ : nullptr);
  if (onLayout) onLayout();
}

bool MediaWidget::PillRect(RECT& rect) const {
  if (!ok_ || !pill_.IsShown()) return false;
  rect = pill_.Bounds();
  return true;
}

void MediaWidget::Position(const RECT* neighbor) {
  hasNeighbor_ = neighbor != nullptr;
  if (neighbor) neighbor_ = *neighbor;
  const auto& t = tracker_.Layout();
  if (!ok_ || !settings_.enabled || !sessions_ || !sessions_->State().present || !t.found || t.hidden ||
      t.fullscreen) {
    pill_.Show(false);
    return;
  }
  const float scale = pill_.Scale();
  const int inset = static_cast<int>(std::lround(pill_.Glass().inset * scale));
  const int height = (t.taskbar.bottom - t.taskbar.top) - 2 * inset;
  const float heightDip = height / scale;
  const int y = t.taskbar.top + inset;
  const int padding = static_cast<int>(std::lround(pill_.Glass().padding * scale));
  const int preferred = static_cast<int>(std::ceil(pill_.PreferredWidth(heightDip) * scale));
  const int minimum = static_cast<int>(std::ceil(pill_.MinWidth(heightDip) * scale));

  int left = 0, right = 0;
  if (t.centered && t.startKnown) {
    // The free space between the Widgets button and the app buttons.
    const int edge = widgetsEdge_ >= 0 ? widgetsEdge_ : static_cast<int>(std::lround(kWidgetsFallback * scale));
    left = t.taskbar.left + edge + static_cast<int>(std::lround(kGapToWidgets * scale));
    right = t.start.left - padding - static_cast<int>(std::lround(kGapToApps * scale));
    if (neighbor && neighbor->left > left && neighbor->left < right) {
      right = neighbor->left - static_cast<int>(std::lround(kGapToApps * scale));
    }
  } else {
    // App buttons on the left: just left of the monitor pill, or of the tray.
    right = (neighbor ? neighbor->left : (t.trayKnown ? t.tray.left - padding : t.taskbar.right)) -
            static_cast<int>(std::lround(kGapToApps * scale));
    left = right - preferred;
  }
  const int width = std::min(preferred, right - left);
  if (width < minimum) {
    if (!loggedNoRoom_) {
      Log(L"Media: no room on the taskbar for the pill right now; hidden until there is.");
      loggedNoRoom_ = true;
    }
    pill_.Show(false);
    return;
  }
  loggedNoRoom_ = false;
  const int x = (t.centered && t.startKnown) ? left : right - width;
  pill_.SetBounds(x, y, width, height, true);
  const bool wasShown = pill_.IsShown();
  pill_.Show(true);
  if (!wasShown) pill_.Invalidate();
  SetWindowPos(pill_.hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
  if (panel_.IsShown()) PlacePanel();
}

void MediaWidget::TogglePanel() {
  if (panel_.IsShown()) {
    panel_.Close();
    return;
  }
  // A click on the pill that just closed the panel (by taking focus away) should not reopen it.
  if (GetTickCount64() - panelClosedAt_ < 250) return;
  mixer_.Snapshot();
  PlacePanel();
  if (!panel_.IsShown()) mixer_.Release();
}

void MediaWidget::PlacePanel() {
  const auto& t = tracker_.Layout();
  if (!t.found) return;  // Explorer is restarting
  const float scale = panel_.Scale();
  const int width = static_cast<int>(std::ceil(MediaPanel::kWidth * scale));
  const int height = static_cast<int>(std::ceil(panel_.DesiredHeight() * scale));
  const RECT pill = pill_.Bounds();
  const int gap = static_cast<int>(8 * scale);
  const int x = std::clamp(static_cast<int>(pill.left), static_cast<int>(t.monitor.left + gap),
                           static_cast<int>(t.monitor.right - gap - width));
  // Sit above where the taskbar is when shown, even if auto-hide slides it away meanwhile.
  const int y = t.monitor.bottom - (t.taskbar.bottom - t.taskbar.top) - gap - height;
  if (panel_.IsShown()) {
    panel_.SetBounds(x, y, width, height);
  } else {
    panel_.SetOrigin((pill.left + pill.right) / 2);
    panel_.Open(x, y, width, height);
  }
}

}  // namespace vitrail::media
