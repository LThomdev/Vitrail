#pragma once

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
  // Places the pill where the taskbar has room (call when the taskbar changes).
  void Position();
  // The pill's screen rectangle, if it is shown.
  bool PillRect(RECT& rect) const;

 private:
  void OnSample();
  void TogglePanel();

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
