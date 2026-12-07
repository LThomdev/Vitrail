#include "shell.h"

#include <objbase.h>
#include <shellapi.h>

#include "../shared/log.h"
#include "../shared/paths.h"
#include "../shared/protocol.h"

namespace vitrail {
namespace {

using InitializeXamlDiagnosticsExFn = HRESULT(WINAPI*)(LPCWSTR endPointName, DWORD pid,
                                                       LPCWSTR wszDllXamlDiagnostics, LPCWSTR wszTAPDllName,
                                                       CLSID tapClsid, LPCWSTR wszInitializationData);

std::wstring ExeDir() {
  wchar_t path[MAX_PATH] = {};
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring dir(path, n);
  const size_t slash = dir.find_last_of(L'\\');
  return slash == std::wstring::npos ? dir : dir.substr(0, slash);
}

// Copies VitrailTap.dll to a uniquely named file in %LOCALAPPDATA%\Vitrail\tap, so a DLL still loaded
// in explorer never blocks a rebuild or an update. Old copies are deleted when no longer loaded.
std::wstring PrepareTapDll() {
  const std::wstring dir = DataFile(L"tap");
  CreateDirectoryW(dir.c_str(), nullptr);

  WIN32_FIND_DATAW fd;
  HANDLE find = FindFirstFileW((dir + L"\\VitrailTap-*.dll").c_str(), &fd);
  if (find != INVALID_HANDLE_VALUE) {
    do {
      DeleteFileW((dir + L"\\" + fd.cFileName).c_str());  // fails harmlessly while loaded
    } while (FindNextFileW(find, &fd));
    FindClose(find);
  }

  FILETIME now;
  GetSystemTimeAsFileTime(&now);
  wchar_t name[64];
  swprintf_s(name, L"\\VitrailTap-%08lX%08lX.dll", now.dwHighDateTime, now.dwLowDateTime);
  const std::wstring target = dir + name;
  const std::wstring source = ExeDir() + L"\\VitrailTap.dll";
  if (!CopyFileW(source.c_str(), target.c_str(), FALSE)) {
    Log(L"[inject] Copying %s failed (%lu).", source.c_str(), GetLastError());
    return {};
  }
  return target;
}

HWND FindTapWindow() { return FindWindowExW(HWND_MESSAGE, nullptr, kTapWindowClass, nullptr); }

}  // namespace

int RunInjectHelper(DWORD hostPid) {
  // Asks XAML Diagnostics in explorer.exe to load VitrailTap.dll (the same mechanism Visual Studio's
  // Live Visual Tree uses). No code is forced into explorer and no admin rights are needed. The
  // connection endpoint lives in this helper, so it stays alive until the DLL has reported in.
  const std::wstring dll = PrepareTapDll();
  if (dll.empty()) return static_cast<int>(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));

  const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  HMODULE xaml = LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  const auto initialize =
      xaml ? reinterpret_cast<InitializeXamlDiagnosticsExFn>(GetProcAddress(xaml, "InitializeXamlDiagnosticsEx"))
           : nullptr;
  if (!initialize) {
    Log(L"[inject] InitializeXamlDiagnosticsEx is not available (%lu).", GetLastError());
    if (SUCCEEDED(co)) CoUninitialize();
    return static_cast<int>(HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND));
  }

  wchar_t initData[32];
  swprintf_s(initData, L"host=%lu", hostPid);
  const HRESULT notFound = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
  const HRESULT exists = HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
  HANDLE adviseFailed = CreateEventW(nullptr, TRUE, FALSE, kTapAdviseFailedEvent);
  HRESULT hr = notFound;
  DWORD explorerPid = 0;
  if (HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr)) GetWindowThreadProcessId(tray, &explorerPid);
  HANDLE explorer = explorerPid ? OpenProcess(SYNCHRONIZE, FALSE, explorerPid) : nullptr;
  const auto explorerExited = [explorer] { return explorer && WaitForSingleObject(explorer, 0) == WAIT_OBJECT_0; };
  // One pass only. "Not found" means XAML is not loaded in Explorer yet (it is still starting), and
  // retrying in this same process keeps failing even after it has loaded, so the host retries with a
  // new helper instead. A name that is taken, or a refused subscription, moves on to the next name.
  for (int endpoint = 1, refusals = 0; explorerPid != 0 && endpoint <= 16; ++endpoint) {
    wchar_t name[48];
    swprintf_s(name, L"VisualDiagConnection%d", endpoint);
    if (adviseFailed) ResetEvent(adviseFailed);
    hr = initialize(name, explorerPid, nullptr, dll.c_str(), CLSID_VitrailTap, initData);
    Log(L"[inject] InitializeXamlDiagnosticsEx(explorer pid %lu, %s): 0x%08X.", explorerPid, name,
        static_cast<unsigned>(hr));
    if (hr == exists) continue;
    if (FAILED(hr)) {
      if (explorerExited()) hr = VITRAIL_E_EXPLORER_EXITED;
      break;
    }

    // Wait for the DLL to report in (control window) or to report a refused subscription.
    const ULONGLONG deadline = GetTickCount64() + 20000;
    bool refused = false;
    bool exited = false;
    while (!FindTapWindow() && GetTickCount64() < deadline) {
      if (explorerExited()) {
        exited = true;
        break;
      }
      if (adviseFailed && WaitForSingleObject(adviseFailed, 100) == WAIT_OBJECT_0) {
        refused = true;
        break;
      }
      if (!adviseFailed) Sleep(100);
    }
    if (FindTapWindow()) {
      Log(L"[inject] VitrailTap is running in explorer.");
      break;
    }
    if (exited) {
      hr = VITRAIL_E_EXPLORER_EXITED;
      Log(L"[inject] Explorer exited while VitrailTap was loading.");
      break;
    }
    if (refused && ++refusals < 4) {
      Log(L"[inject] XAML refused the subscription on %s; trying the next endpoint.", name);
      continue;
    }
    hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    Log(L"[inject] VitrailTap did not report in. See tap.log.");
    break;
  }
  if (adviseFailed) CloseHandle(adviseFailed);
  if (explorer) CloseHandle(explorer);
  if (SUCCEEDED(co)) CoUninitialize();
  return static_cast<int>(hr);
}

ShellStyler::~ShellStyler() {
  if (wait_) UnregisterWaitEx(wait_, INVALID_HANDLE_VALUE);
  if (helper_) CloseHandle(helper_);
}

bool ShellStyler::IsActive() const { return FindTapWindow() != nullptr; }

namespace {

DWORD ShellPid() {
  DWORD pid = 0;
  if (HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr)) GetWindowThreadProcessId(tray, &pid);
  return pid;
}

}  // namespace

bool RestartExplorer() {
  const DWORD pid = ShellPid();
  HANDLE explorer = pid ? OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid) : nullptr;
  if (!explorer) return false;
  Log(L"Restarting Explorer (pid %lu).", pid);
  // Exit code 1 means "the user chose Exit Explorer" and Windows does NOT restart the shell then.
  // Use the same code as Task Manager's End task, after which Windows starts a new shell.
  const bool ok = TerminateProcess(explorer, 0xFFFFFFFF) != FALSE;
  if (ok) WaitForSingleObject(explorer, 5000);
  CloseHandle(explorer);
  if (!ok) return false;

  // Safety net: if Windows has not started a new shell within 10 seconds, start it ourselves.
  // (The host never runs inside an app package, so the new Explorer gets a normal context.)
  for (int i = 0; i < 100; ++i) {
    const DWORD now = ShellPid();
    if (now != 0 && now != pid) return true;
    Sleep(100);
  }
  wchar_t path[MAX_PATH];
  GetWindowsDirectoryW(path, MAX_PATH);
  wcscat_s(path, L"\\explorer.exe");
  Log(L"Windows did not restart Explorer. Starting %s.", path);
  ShellExecuteW(nullptr, L"open", path, nullptr, nullptr, SW_SHOWNORMAL);
  return true;
}

void ShellStyler::Apply() {
  if (helper_) return;
  if (HWND tap = FindTapWindow()) {
    DWORD_PTR result = 0;
    const bool ok = SendMessageTimeoutW(tap, WM_TAP_ATTACH, GetCurrentProcessId(), 0, SMTO_ABORTIFHUNG | SMTO_BLOCK,
                                        5000, &result) != 0 && result == 1;
    Log(L"Reattach to the styling DLL already in Explorer %s.", ok ? L"confirmed" : L"failed");
    PostMessageW(notify_, WM_VITRAIL_SHELL_DONE, static_cast<WPARAM>(ok ? S_OK : HRESULT_FROM_WIN32(ERROR_TIMEOUT)), 0);
    return;
  }
  DWORD explorerPid = 0;
  if (HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr)) GetWindowThreadProcessId(tray, &explorerPid);
  wchar_t used[64];
  swprintf_s(used, kTapUsedEventFormat, explorerPid);
  if (HANDLE marker = explorerPid ? OpenEventW(SYNCHRONIZE, FALSE, used) : nullptr) {
    CloseHandle(marker);
    Log(L"The styling DLL was unloaded from this Explorer (pid %lu) earlier. Not injecting again.", explorerPid);
    PostMessageW(notify_, WM_VITRAIL_SHELL_DONE, static_cast<WPARAM>(VITRAIL_E_EXPLORER_USED), 0);
    return;
  }
  wchar_t exe[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  wchar_t cmd[MAX_PATH + 64];
  swprintf_s(cmd, L"\"%s\" --inject %lu", exe, GetCurrentProcessId());

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    Log(L"Starting the inject helper failed (%lu).", GetLastError());
    PostMessageW(notify_, WM_VITRAIL_SHELL_DONE, static_cast<WPARAM>(HRESULT_FROM_WIN32(GetLastError())), 0);
    return;
  }
  CloseHandle(pi.hThread);
  helper_ = pi.hProcess;
  RegisterWaitForSingleObject(&wait_, helper_, OnHelperExited, this, INFINITE, WT_EXECUTEONLYONCE);
  Log(L"Inject helper started (pid %lu).", pi.dwProcessId);
}

VOID CALLBACK ShellStyler::OnHelperExited(PVOID context, BOOLEAN) {
  auto* self = static_cast<ShellStyler*>(context);
  DWORD code = static_cast<DWORD>(E_FAIL);
  GetExitCodeProcess(self->helper_, &code);
  PostMessageW(self->notify_, WM_VITRAIL_SHELL_DONE, code, 0);
}

void ShellStyler::OnHelperDone() {
  if (wait_) {
    UnregisterWaitEx(wait_, INVALID_HANDLE_VALUE);
    wait_ = nullptr;
  }
  if (helper_) {
    CloseHandle(helper_);
    helper_ = nullptr;
  }
}

namespace {

bool SendToTap(UINT msg, DWORD timeoutMs, const wchar_t* what) {
  HWND tap = FindTapWindow();
  if (!tap) return true;
  DWORD_PTR result = 0;
  const LRESULT sent = SendMessageTimeoutW(tap, msg, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, timeoutMs, &result);
  const bool ok = sent != 0 && result == 1;
  Log(L"%s request %s.", what, ok ? L"confirmed" : L"not confirmed (timeout or error)");
  return ok;
}

}  // namespace

bool ShellStyler::Restore(DWORD timeoutMs) { return SendToTap(WM_TAP_DETACH, timeoutMs, L"Restore"); }

bool ShellStyler::Unload(DWORD timeoutMs) { return SendToTap(WM_TAP_UNLOAD, timeoutMs, L"Unload"); }

void ShellStyler::Reload() {
  if (HWND tap = FindTapWindow()) PostMessageW(tap, WM_TAP_RELOAD, 0, 0);
}

void ShellStyler::Post(UINT msg, WPARAM wp, LPARAM lp) {
  if (HWND tap = FindTapWindow()) PostMessageW(tap, msg, wp, lp);
}

bool ShellStyler::Dump() {
  HWND tap = FindTapWindow();
  if (!tap) return false;
  DWORD_PTR result = 0;
  return SendMessageTimeoutW(tap, WM_TAP_DUMP, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 10000, &result) != 0;
}

}  // namespace vitrail
