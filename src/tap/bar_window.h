#pragma once

#include <array>
#include <vector>

#include "../shared/common.h"
#include "../shared/protocol.h"

namespace vitrail::tap {

// The primary taskbar's window (Shell_TrayWnd). What it changes there:
//   * the window region: holes where Vitrail's own pills are. While the taskbar has the focus it is in a
//     window band above every ordinary topmost window, so without the holes it would take their clicks.
//     It draws nothing there, so the holes don't show.
//   * over a full-screen app, when the host asks for it: the place in the window order, and a region that
//     leaves only the app buttons.
// Restore() undoes both. XAML thread only, which is also the thread that owns the taskbar's window.
class BarWindow {
 public:
  ~BarWindow() { Restore(); }

  // In pixels from the taskbar window's top left corner. Empty: no hole.
  void SetHole(size_t index, const RECT& hole);
  void Raise(BarOverFullscreen mode);
  BarOverFullscreen Raised() const { return raised_; }
  // What stays visible with BarOverFullscreen::Apps. Empty: not known, show everything.
  void SetAppsArea(const std::vector<RECT>& area);
  void Restore();

 private:
  static LRESULT CALLBACK SubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref);
  bool Find();
  void UpdateRegion();
  bool FullscreenStillThere() const;

  HWND hwnd_ = nullptr;
  bool regionSet_ = false;
  std::array<RECT, kBarHoles> holes_{};
  std::vector<RECT> apps_;
  BarOverFullscreen raised_ = BarOverFullscreen::Off;
  HWND fullscreen_ = nullptr;  // the app it was brought up over
  HWND place_ = nullptr;  // what the subclass puts in as hwndInsertAfter
};

}  // namespace vitrail::tap
