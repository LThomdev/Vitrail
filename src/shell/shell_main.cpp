// Entry points of VitrailShell.dll, the glass for the Start menu and Quick Settings. Vitrail.exe loads
// it into those processes with a short-lived WH_GETMESSAGE hook on their threads (XAML Diagnostics,
// which loads VitrailTap.dll into Explorer, refuses them). See shell_controller.h.

#include "../shared/log.h"
#include "shell_controller.h"

namespace vitrail::shell {
HMODULE g_module = nullptr;
}  // namespace vitrail::shell

// The hook procedure. Windows loads this DLL into the hooked thread's process to call it; it only
// looks at the thread, and never changes the message.
extern "C" LRESULT CALLBACK ShellHook(int code, WPARAM wp, LPARAM lp) {
  if (code >= 0) {
    try {
      vitrail::shell::OnHookCall();
    } catch (...) {
    }
  }
  return CallNextHookEx(nullptr, code, wp, lp);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    vitrail::shell::g_module = instance;
    vitrail::SetLogFileName(L"shell.log");
  }
  return TRUE;
}
