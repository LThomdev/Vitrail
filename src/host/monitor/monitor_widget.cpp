#include "monitor_widget.h"

#include <shellapi.h>

#include <algorithm>
#include <cmath>

#include "../../shared/log.h"

namespace vitrail::monitor {
namespace {

constexpr UINT WM_MONITOR_SAMPLE = WM_APP + 50;
constexpr float kGapToTray = 12.0f;  // DIPs between the pill and the tray area
constexpr float kGapToApps = 12.0f;  // DIPs between the pill and the app buttons
constexpr float kLeftReserve = 160.0f;  // DIPs at the left end kept free for the widgets button

void OpenTaskManager() {
  SHELLEXECUTEINFOW info{sizeof(info)};
  info.lpVerb = L"open";
  info.lpFile = L"taskmgr.exe";
  info.nShow = SW_SHOWNORMAL;
  if (ShellExecuteExW(&info)) {
    Log(L"System monitor: opened Task Manager.");
  } else {
    Log(L"System monitor: Task Manager could not be opened (%lu).", GetLastError());
  }
}

}  // namespace

MonitorWidget::MonitorWidget(const MonitorSettings& settings, const GlassSettings& glass) : settings_(settings) {
  try {
    if (!pill_.Create() || !panel_.Create()) return;
    pill_.SetGlass(glass);
    panel_.SetGlass(glass);
    pill_.SetFolded(settings.folded);
    pill_.onClick = [this] { TogglePanel(); };
    pill_.onRightClick = [] { OpenTaskManager(); };
    pill_.onFold = [this](bool folded) {
      settings_.folded = folded;
      MonitorSettings::SaveFolded(folded);
      Position();
    };
    pill_.onOtherMessage = [this](UINT msg, WPARAM, LPARAM) {
      if (msg == WM_MONITOR_SAMPLE) OnSample();
    };
    panel_.onClosed = [this] { panelClosedAt_ = GetTickCount64(); };
    sampler_ = std::make_unique<Sampler>(pill_.hwnd(), WM_MONITOR_SAMPLE);
    tracker_ = std::make_unique<ui::TaskbarTracker>([this] { Position(); });
    ok_ = true;
    Position();  // the tracker's first report came while tracker_ was still being assigned
    Log(L"System monitor started.");
  } catch (...) {
    Log(L"The system monitor could not start (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
  }
}

MonitorWidget::~MonitorWidget() {
  tracker_.reset();
  sampler_.reset();
}

void MonitorWidget::ApplySettings(const MonitorSettings& settings, const GlassSettings& glass) {
  settings_ = settings;
  pill_.SetFolded(settings.folded);
  pill_.SetGlass(glass);
  panel_.SetGlass(glass);
  loggedNoRoom_ = false;
  Position();
}

void MonitorWidget::OnTaskbarCreated() {
  if (tracker_) tracker_->Reattach();
}

void MonitorWidget::OnSample() {
  if (!sampler_) return;
  Sample s;
  if (sampler_->Latest(s)) pill_.SetSample(s);
  if (panel_.IsShown()) panel_.SetHistory(sampler_->Snapshot());
}

void MonitorWidget::Position() {
  if (!tracker_) return;
  const auto& t = tracker_->Layout();
  if (!t.found || t.hidden || t.fullscreen) {
    pill_.Show(false);
    return;
  }
  const float scale = pill_.Scale();
  const int inset = static_cast<int>(std::lround(pill_.Glass().inset * scale));
  const int height = (t.taskbar.bottom - t.taskbar.top) - 2 * inset;
  const int width = static_cast<int>(std::ceil(pill_.PreferredWidth() * scale));
  const int y = t.taskbar.top + inset;
  const int padding = static_cast<int>(std::lround(pill_.Glass().padding * scale));

  // Right slot: just left of the tray. Left slot: just left of the app buttons (centered taskbar only).
  const int trayLeft = t.trayKnown ? t.tray.left - padding : t.taskbar.right;
  const int rightX = trayLeft - static_cast<int>(kGapToTray * scale) - width;
  int appsLeft = t.taskbar.left, appsRight = t.taskbar.left;
  if (t.startKnown && t.centered) {
    // The app buttons are centered, so their right edge mirrors the Start button's left edge.
    const int center = (t.taskbar.left + t.taskbar.right) / 2;
    appsLeft = t.start.left - padding;
    appsRight = 2 * center - t.start.left + padding;
  }
  const int gapToApps = static_cast<int>(kGapToApps * scale);
  // Without the tray's position (Explorer still starting), the right slot could cover the tray.
  const bool rightFits = t.trayKnown && (!t.centered || rightX >= appsRight + gapToApps);
  const int leftX = appsLeft - gapToApps - width;
  const bool leftFits = t.centered && leftX >= t.taskbar.left + static_cast<int>(kLeftReserve * scale);

  int x = 0;
  bool place = false;
  switch (settings_.position) {
    case MonitorSettings::Position::Auto:
      if (rightFits) x = rightX, place = true;
      else if (leftFits) x = leftX, place = true;
      break;
    case MonitorSettings::Position::Right:
      x = rightX, place = rightFits;
      break;
    case MonitorSettings::Position::Left:
      x = leftX, place = leftFits;
      break;
  }
  if (!place || !settings_.enabled) {
    if (!place && !loggedNoRoom_) {
      Log(L"System monitor: no room on the taskbar for the pill right now; hidden until there is.");
      loggedNoRoom_ = true;
    }
    pill_.Show(false);
    return;
  }
  loggedNoRoom_ = false;
  pill_.SetBounds(x, y, width, height);
  const bool wasShown = pill_.IsShown();
  pill_.Show(true);
  if (!wasShown) pill_.Invalidate();
  // Stay above the taskbar, which Explorer raises whenever it is clicked or slides in.
  SetWindowPos(pill_.hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void MonitorWidget::TogglePanel() {
  if (panel_.IsShown()) {
    panel_.Close();
    return;
  }
  // A click on the pill that just closed the panel (by taking focus away) should not reopen it.
  if (GetTickCount64() - panelClosedAt_ < 250) return;
  const auto& t = tracker_->Layout();
  const float scale = panel_.Scale();
  const int width = static_cast<int>(std::ceil(MonitorPanel::kWidth * scale));
  const int height = static_cast<int>(std::ceil(MonitorPanel::Height() * scale));
  RECT pill{};
  GetWindowRect(pill_.hwnd(), &pill);
  const int gap = static_cast<int>(8 * scale);
  int x = (pill.left + pill.right) / 2 - width / 2;
  x = std::clamp(static_cast<int>(x), static_cast<int>(t.monitor.left + gap), static_cast<int>(t.monitor.right - gap - width));
  // Sit above where the taskbar is when shown, even if auto-hide slides it away meanwhile.
  const int taskbarHeight = t.taskbar.bottom - t.taskbar.top;
  const int y = t.monitor.bottom - taskbarHeight - gap - height;
  panel_.Open(x, y, width, height, sampler_->Snapshot());
}

}  // namespace vitrail::monitor
