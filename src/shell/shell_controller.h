#pragma once

#include <memory>
#include <vector>

#include "../shared/glass_settings.h"
#include "../tap/winrt_includes.h"
#include "glass_layer.h"

namespace vitrail::shell {

extern HMODULE g_module;

// Called by the hook procedure on every thread it runs on (see ShellHook in shell_main.cpp).
void OnHookCall();

// Everything VitrailShell.dll does on one XAML thread of the Start menu or Quick Settings process.
// It owns a message-only window on that thread, through which the host talks to it, and does all
// XAML work there.
class ThreadController {
 public:
  // Creates the controller for the calling thread, if that thread runs XAML.
  static bool CreateForThisThread();

 private:
  ThreadController() = default;
  ~ThreadController();

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  static VOID CALLBACK OnHostExited(PVOID context, BOOLEAN timedOut);
  LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp);

  void Attach(DWORD hostPid);
  void Detach();
  void Unload();
  void WatchHost(DWORD pid);
  void Subscribe();
  void Unsubscribe();
  // Looks for the acrylic panels below every known root and puts glass on the new ones.
  void Scan();
  void ScanBelow(const wux::DependencyObject& node, int depth);
  void AddRoot(const wux::DependencyObject& element);
  // Cheap check when the panel opens: glass still in place? If not, scan again.
  void Check();
  void ScheduleCheck(UINT delayMs);
  bool Enabled() const;

  HWND hwnd_ = nullptr;
  HANDLE hostProcess_ = nullptr;
  HANDLE hostWait_ = nullptr;
  bool attached_ = false;
  GlassSettings settings_;
  std::vector<winrt::weak_ref<wux::UIElement>> roots_;
  std::vector<std::unique_ptr<GlassLayer>> layers_;
  winrt::event_token gotFocusToken_{};
  wux::Window::Activated_revoker activatedRevoker_;
  wux::Window::VisibilityChanged_revoker visibilityRevoker_;
  bool loggedUnknown_ = false;
};

}  // namespace vitrail::shell
