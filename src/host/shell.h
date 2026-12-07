#pragma once

#include "../shared/common.h"

namespace vitrail {

// Posted to the host window when an injection attempt ends. wParam = HRESULT (as exit code).
inline constexpr UINT WM_VITRAIL_SHELL_DONE = WM_APP + 3;

// Apply() result when the DLL was unloaded from this Explorer by the kill switch: injecting again into
// the same explorer.exe can crash it, so styling waits for an Explorer restart.
inline constexpr HRESULT VITRAIL_E_EXPLORER_USED = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0201);
// Inject helper result when explorer.exe exited while the DLL was being loaded into it.
inline constexpr HRESULT VITRAIL_E_EXPLORER_EXITED = HRESULT_FROM_WIN32(ERROR_PROCESS_ABORTED);

// Terminates the shell's explorer.exe; Windows starts a fresh one. Returns false if it was not found.
bool RestartExplorer();

// Entry point of "Vitrail.exe --inject <hostPid>": a short-lived helper process that asks Windows to
// load VitrailTap.dll into explorer.exe through XAML Diagnostics. Running it in a separate process
// keeps the XAML runtime out of the long-running host. Returns an HRESULT as the exit code.
int RunInjectHelper(DWORD hostPid);

// Host-side control of the taskbar styling DLL.
class ShellStyler {
 public:
  explicit ShellStyler(HWND notifyWindow) : notify_(notifyWindow) {}
  ~ShellStyler();

  // Styles the taskbar. Reattaches to the DLL if it is already in Explorer (dormant), otherwise injects
  // it from a helper process. The outcome always arrives as WM_VITRAIL_SHELL_DONE.
  void Apply();
  // Asks the DLL to restore the original taskbar and go dormant. True if it confirmed, or is not there.
  bool Restore(DWORD timeoutMs);
  // Asks the DLL to restore the original taskbar and unload itself (kill switch).
  bool Unload(DWORD timeoutMs);
  // Asks the DLL to re-read settings.ini.
  void Reload();
  // Asks the DLL to write the taskbar's visual tree to tap-tree.txt.
  bool Dump();

  // Posts one of protocol.h's messages to the DLL, if it is there.
  void Post(UINT msg, WPARAM wp, LPARAM lp);

  bool IsActive() const;
  bool Busy() const { return helper_ != nullptr; }
  // Call when WM_VITRAIL_SHELL_DONE arrives.
  void OnHelperDone();

 private:
  static VOID CALLBACK OnHelperExited(PVOID context, BOOLEAN timedOut);

  HWND notify_;
  HANDLE helper_ = nullptr;
  HANDLE wait_ = nullptr;
};

}  // namespace vitrail
