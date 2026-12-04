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
  bool fullscreen = false;  // a full-screen app (game, video, slideshow) is in front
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

 private:
  static void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD thread,
                                  DWORD time);
  static LRESULT CALLBACK AppBarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  void Unhook();
  void Update();
  bool ForegroundIsFullscreen() const;

  std::function<void()> onChange_;
  HWND taskbar_ = nullptr;
  HWND trayWnd_ = nullptr;
  HWND startWnd_ = nullptr;
  HWINEVENTHOOK locationHook_ = nullptr;
  HWINEVENTHOOK foregroundHook_ = nullptr;
  HWND appBar_ = nullptr;
  bool appBarRegistered_ = false;
  bool fullscreenApp_ = false;
  TaskbarLayout layout_;
};

}  // namespace vitrail::ui
