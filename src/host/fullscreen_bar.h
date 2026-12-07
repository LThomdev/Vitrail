#pragma once

#include <functional>

#include "../shared/common.h"
#include "ui/taskbar_tracker.h"

namespace vitrail {

// Brings the taskbar (or only its app buttons) up over a full-screen app when the pointer rests on the
// bottom edge of the screen, and puts it back when the pointer has left it.
//
// Nothing polls while a full-screen app runs: an invisible window, one pixel high, lies along the bottom
// edge and hears about the pointer. It has no content and never takes the focus. While the taskbar is up,
// a timer looks ten times a second whether it is still wanted. VitrailTap.dll does the raising.
class FullscreenBar {
 public:
  // `raise` passes the request on to the DLL. `changed` runs after the taskbar went up or down.
  FullscreenBar(ui::TaskbarTracker& tracker, std::function<void(BarOverFullscreen)> raise,
                std::function<void()> changed);
  ~FullscreenBar();
  FullscreenBar(const FullscreenBar&) = delete;
  FullscreenBar& operator=(const FullscreenBar&) = delete;

  // mode: the setting, or Off while the DLL isn't there to do it.
  void SetMode(BarOverFullscreen mode);
  // Call when the tracker reports a change.
  void Update();

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  void ShowEdge(bool show);
  void OnDwell();
  void OnWatch();
  void Raise();
  void Lower();
  bool PointerUsesBar() const;

  ui::TaskbarTracker& tracker_;
  std::function<void(BarOverFullscreen)> raise_;
  std::function<void()> changed_;
  BarOverFullscreen mode_ = BarOverFullscreen::Off;
  HWND edge_ = nullptr;
  bool edgeShown_ = false;
  bool dwelling_ = false;
  bool raised_ = false;
  bool autoHide_ = false;
  bool cameUp_ = false;       // auto-hide has slid it in since Raise
  ULONGLONG raisedAt_ = 0;
  ULONGLONG lastUsed_ = 0;
};

}  // namespace vitrail
