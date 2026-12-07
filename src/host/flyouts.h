#pragma once

#include <array>

#include "../shared/common.h"
#include "../shared/glass_settings.h"

namespace vitrail {

// Posted to the host window by FlyoutStyler's helpers.
inline constexpr UINT WM_VITRAIL_FLYOUT_LOADED = WM_APP + 4;  // wParam = part, lParam = 1 if the DLL reported in
inline constexpr UINT WM_VITRAIL_FLYOUT_EXITED = WM_APP + 5;  // wParam = part: its process exited

// Host side of VitrailShell.dll, the glass on the Start menu and Quick Settings.
//
// The DLL is loaded with a WH_GETMESSAGE hook on the target's GUI threads, held for a few seconds
// from a helper thread; once loaded it keeps itself loaded (dormant when Vitrail quits, so the next
// Vitrail reattaches without loading it again). The kill switch unloads it.
class FlyoutStyler {
 public:
  // timerId: a timer of `notify` reserved for FlyoutStyler; pass its WM_TIMER on to OnTimer().
  FlyoutStyler(HWND notify, UINT_PTR timerId);
  ~FlyoutStyler();
  FlyoutStyler(const FlyoutStyler&) = delete;
  FlyoutStyler& operator=(const FlyoutStyler&) = delete;

  // Brings both parts in line with settings.ini: loads the DLL where the glass is wanted and it is
  // not there yet, tells the loaded ones to reapply or to restore.
  void Apply(const GlassSettings& glass);
  // Restores both parts; the DLL stays, dormant. True if every loaded one confirmed.
  bool Restore(DWORD timeoutMs);
  // Kill switch: restores both parts and unloads the DLL. A process that doesn't answer is ended;
  // Windows starts it again, as it was.
  void Unload(DWORD timeoutMs);

  // attach: go on and put the glass on. False (safe mode came on meanwhile): leave the DLL dormant.
  void OnLoaded(WPARAM part, LPARAM reported, bool attach);
  // A part's process exited. Returns that part's name if the crash guard just turned its glass off
  // for this session (it exited twice within 5 minutes with the glass on), otherwise nullptr.
  const wchar_t* OnExited(WPARAM part);
  void OnTimer();
  // Explorer is restarting (or just did): Start's process goes with it, which is not a crash.
  void NoteExplorerRestart();

 private:
  struct Target {
    const wchar_t* exe;
    const wchar_t* name;
    bool wanted = false;   // glass on in settings.ini
    DWORD pid = 0;         // process being watched
    HANDLE process = nullptr;
    HANDLE wait = nullptr;
    bool loading = false;  // a helper thread is loading the DLL
    bool styled = false;   // the DLL was told to apply the glass
    int retries = 0;
    ULONGLONG lastStyledExit = 0;
    bool guardOff = false;  // crash guard: no glass on this part until Vitrail restarts
  };

  void Watch(size_t part, DWORD pid);
  void StopWatching(Target& target);
  static VOID CALLBACK OnProcessExited(PVOID context, BOOLEAN timedOut);

  HWND notify_;
  UINT_PTR timerId_;
  ULONGLONG explorerRestartAt_ = 0;
  std::array<Target, 2> targets_;
  // Context for the exit waits: the part index, as a pointer-sized value.
  struct WaitContext {
    FlyoutStyler* self;
    size_t part;
  };
  std::array<WaitContext, 2> waitContexts_;
};

}  // namespace vitrail
