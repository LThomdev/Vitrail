#pragma once

#include <vector>

#include "../shared/glass_settings.h"
#include "bar_window.h"
#include "styler.h"
#include "winrt_includes.h"

namespace vitrail::tap {

// This DLL's module handle (set in DllMain).
extern HMODULE g_module;

// Everything VitrailTap.dll does inside explorer.exe. All XAML work happens on explorer's XAML
// thread: in visual tree callbacks and in the window procedure of a message-only window that is
// created on that thread.
class Controller {
 public:
  static Controller& Get();

  // Called from IObjectWithSite::SetSite when XAML Diagnostics connects.
  void Start(winrt::com_ptr<IXamlDiagnostics> diagnostics);

  // Visual tree callbacks (XAML thread).
  void OnVisualTreeChange(const ParentChildRelation& relation, const VisualElement& element,
                          VisualMutationType mutation);

  bool ShuttingDown() const { return shuttingDown_; }

 private:
  Controller() = default;

  void EnsureWindow();
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  static VOID CALLBACK OnHostExited(PVOID context, BOOLEAN timedOut);
  static DWORD WINAPI AdviseThread(LPVOID param);
  static DWORD WINAPI UnloadThread(LPVOID param);
  void WatchHost(DWORD pid);
  void Track(const wux::UIElement& element);
  std::vector<wux::UIElement> Roots() const;
  void DumpTree();
  void ApplyAll();
  void ScheduleRelayout();
  // Restores every taskbar and stops following the host; the DLL stays loaded for the next attach.
  void Detach();
  // Restores every taskbar and unloads the DLL (kill switch only; see kTapUsedEventFormat).
  void Unload();

  winrt::com_ptr<IXamlDiagnostics> diagnostics_;
  winrt::com_ptr<IVisualTreeServiceCallback2> watcher_;
  HWND hwnd_ = nullptr;
  DWORD uiThreadId_ = 0;
  HANDLE hostProcess_ = nullptr;
  HANDLE hostWait_ = nullptr;
  bool shuttingDown_ = false;
  // Taskbar.TaskbarFrame and SystemTray.SystemTrayFrame elements seen so far (one per taskbar).
  std::vector<winrt::weak_ref<wux::UIElement>> tracked_;
  std::vector<std::unique_ptr<TaskbarStyler>> stylers_;
  GlassSettings settings_;
  BarWindow bar_;
  void UpdateAppsArea();  // for BarOverFullscreen::Apps
  bool relayoutPending_ = false;
  bool dormant_ = false;
  int applyRetries_ = 0;
};

}  // namespace vitrail::tap
