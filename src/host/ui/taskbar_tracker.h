#pragma once

#include <functional>

#include "../../shared/common.h"

namespace vitrail::ui {

// Where the primary taskbar's parts are, in physical screen pixels.
struct TaskbarLayout {
  bool found = false;
  RECT taskbar{};         // Shell_TrayWnd
  RECT tray{};            // TrayNotifyWnd: the notification area and clock
  RECT start{};           // the Start button, i.e. the left edge of the app buttons
  bool trayKnown = false;
  bool startKnown = false;
  bool centered = false;  // app buttons centered (Windows 11 default) rather than left-aligned
  RECT monitor{};
  bool hidden = false;      // auto-hide has slid it off screen
  // A full-screen app (game, video, slideshow) is in front, and the widgets don't belong over it.
  bool fullscreen = false;
};

// Follows the taskbar without polling: WinEvent hooks for its windows moving (auto-hide, tray growing,
// app buttons shifting) and for foreground changes, plus an app bar registration, which is how Windows
// tells desktop tools that a full-screen app has started or stopped (ABN_FULLSCREENAPP). Nothing is
// loaded into Explorer. One instance per process.
class TaskbarTracker {
 public:
  explicit TaskbarTracker(std::function<void()> onChange);
  ~TaskbarTracker();
  TaskbarTracker(const TaskbarTracker&) = delete;
  TaskbarTracker& operator=(const TaskbarTracker&) = delete;

  // Finds the taskbar again and re-hooks. Call after TaskbarCreated (Explorer restarted).
  void Reattach();
  const TaskbarLayout& Layout() const { return layout_; }
  HWND Taskbar() const { return taskbar_; }

  // A full-screen app is in front on the taskbar's display.
  bool FullscreenHere() const { return fullscreenApp_ && fullscreenHere_; }
  // The taskbar was brought up over the full-screen app (or put back). Meanwhile, the taskbar and its menus
  // getting the focus doesn't count as leaving the app.
  void SetRaised(BarOverFullscreen raised);
  // The taskbar, Start, one of their menus or one of Vitrail's windows has the focus.
  bool ShellInFront() const;

 private:
  static void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD thread,
                                  DWORD time);
  static LRESULT CALLBACK AppBarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  void Unhook();
  void Update();
  bool ForegroundIsFullscreen();
  void CheckAgainLater();

  std::function<void()> onChange_;
  HWND taskbar_ = nullptr;
  HWND trayWnd_ = nullptr;
  HWND startWnd_ = nullptr;
  HWINEVENTHOOK locationHook_ = nullptr;
  HWINEVENTHOOK foregroundHook_ = nullptr;
  HWND appBar_ = nullptr;
  bool appBarRegistered_ = false;
  bool fullscreenApp_ = false;
  bool fullscreenHere_ = false;
  bool reportedHere_ = false;  // FullscreenHere() as of the last Update
  int checks_ = 0;
  BarOverFullscreen raised_ = BarOverFullscreen::Off;
  TaskbarLayout layout_;
};

}  // namespace vitrail::ui
