#pragma once

#include <functional>
#include <memory>

#include "../../shared/glass_settings.h"
#include "../ui/taskbar_tracker.h"
#include "monitor_panel.h"
#include "monitor_pill.h"
#include "monitor_settings.h"
#include "sampler.h"

namespace vitrail::monitor {

// Goal 2: the system monitor pill on the taskbar and its panel. All of it runs in Vitrail's own
// process and windows; nothing is loaded into Explorer.
class MonitorWidget {
 public:
  MonitorWidget(const MonitorSettings& settings, const GlassSettings& glass, const ui::TaskbarTracker& tracker);
  ~MonitorWidget();

  bool Ok() const { return ok_; }
  void ApplySettings(const MonitorSettings& settings, const GlassSettings& glass);
  // Places the pill where the taskbar has room (call when the taskbar changes). It leaves `reserve` pixels
  // free on its left for the clipboard pill, and shows less if it has to for that.
  void Position(int reserve);
  // The pill was folded or unfolded: the widgets have to be placed again.
  std::function<void()> onLayout;
  // The pill's screen rectangle, if it is shown.
  bool PillRect(RECT& rect) const;

 private:
  void OnSample();
  void PlacePill(int reserve);
  void TogglePanel();
  void UpdateNotify();  // samples reach the UI thread only while the pill or the panel shows them

  bool ok_ = false;
  MonitorSettings settings_;
  MonitorPill pill_;
  MonitorPanel panel_;
  std::unique_ptr<Sampler> sampler_;
  const ui::TaskbarTracker* tracker_ = nullptr;
  ULONGLONG panelClosedAt_ = 0;
  bool loggedNoRoom_ = false;
};

}  // namespace vitrail::monitor
