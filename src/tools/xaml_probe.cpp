// xaml_probe.exe <process name or pid> [thread id | --remote]: a development tool that loads the
// read-only xaml_probe.dll into a shell process (see xaml_probe_dll.cpp for what it records).
// Start's window is hidden from window enumeration: find its thread with WindowFromPoint while Start
// is open and pass it. A loaded probe stays until the process restarts.

#include <windows.h>

#include <objbase.h>
#include <tlhelp32.h>

#include <cstdio>
#include <string>

namespace {

using InitializeXamlDiagnosticsExFn = HRESULT(WINAPI*)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, CLSID, LPCWSTR);
constexpr CLSID kProbeClsid = {0x85666cc3, 0x51e1, 0x4b9a, {0x9d, 0x98, 0xaa, 0x12, 0x71, 0x2d, 0x58, 0x72}};

DWORD FindProcess(const std::wstring& name) {
  DWORD pid = 0;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  PROCESSENTRY32W entry{sizeof(entry)};
  for (BOOL ok = Process32FirstW(snap, &entry); ok; ok = Process32NextW(snap, &entry)) {
    if (_wcsicmp(entry.szExeFile, name.c_str()) == 0) pid = entry.th32ProcessID;
  }
  CloseHandle(snap);
  return pid;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc < 2) {
    wprintf(L"usage: xaml_probe <process.exe | pid>\n");
    return 2;
  }
  DWORD pid = wcstoul(argv[1], nullptr, 10);
  if (!pid) pid = FindProcess(argv[1]);
  if (!pid) {
    wprintf(L"process %s not found\n", argv[1]);
    return 1;
  }

  // XAML loads the DLL by path. A fresh copy each time, so a copy still loaded never blocks a rebuild.
  wchar_t exe[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring dir = exe;
  dir = dir.substr(0, dir.find_last_of(L'\\'));
  wchar_t local[MAX_PATH] = {};
  GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
  const std::wstring target = std::wstring(local) + L"\\Vitrail\\probe-" + std::to_wstring(GetTickCount64()) + L".dll";
  if (!CopyFileW((dir + L"\\xaml_probe.dll").c_str(), target.c_str(), FALSE)) {
    wprintf(L"copy failed (%lu)\n", GetLastError());
    return 1;
  }

  if (argc > 2 && _wcsicmp(argv[2], L"--remote") == 0) {
    // Connect from outside (works for explorer.exe, refused by Start and the flyouts).
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HMODULE xaml = LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto initialize =
        xaml ? reinterpret_cast<InitializeXamlDiagnosticsExFn>(GetProcAddress(xaml, "InitializeXamlDiagnosticsEx")) : nullptr;
    if (!initialize) return 1;
    HRESULT hr = E_FAIL;
    for (int endpoint = 1; endpoint <= 8; ++endpoint) {
      wchar_t name[48];
      swprintf_s(name, L"VitrailProbe%d", endpoint);
      hr = initialize(name, pid, nullptr, target.c_str(), kProbeClsid, L"");
      wprintf(L"InitializeXamlDiagnosticsEx(pid %lu, %s): 0x%08X\n", pid, name, static_cast<unsigned>(hr));
      if (hr != HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) break;
    }
    if (SUCCEEDED(hr)) Sleep(8000);  // keep the endpoint alive while the probe connects
    return SUCCEEDED(hr) ? 0 : 1;
  }

  // Default: a WH_GETMESSAGE hook on the thread of one of the process's windows makes Windows load the
  // DLL there; the DLL then connects XAML Diagnostics from inside (see ProbeHook).
  struct Find {
    DWORD pid;
    DWORD thread = 0;
    wchar_t cls[128] = {};
  } find{pid};
  // `xaml_probe <process> <thread id>`: hook that thread (Start's window is hidden from enumeration;
  // find its thread with WindowFromPoint while Start is open).
  if (argc > 2 && wcstoul(argv[2], nullptr, 10)) {
    find.thread = wcstoul(argv[2], nullptr, 10);
    wcscpy_s(find.cls, L"(thread given)");
  }
  if (!find.thread) EnumWindows(
      [](HWND hwnd, LPARAM lp) -> BOOL {
        auto* f = reinterpret_cast<Find*>(lp);
        DWORD owner = 0;
        const DWORD thread = GetWindowThreadProcessId(hwnd, &owner);
        if (owner != f->pid) return TRUE;
        wchar_t cls[128] = {};
        GetClassNameW(hwnd, cls, 128);
        // The XAML window: a CoreWindow (Start, notifications) or Quick Settings' own class.
        const bool xamlWindow = wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 || wcscmp(cls, L"ControlCenterWindow") == 0;
        if (xamlWindow || !f->thread) {
          f->thread = thread;
          wcscpy_s(f->cls, cls);
        }
        return xamlWindow ? FALSE : TRUE;
      },
      reinterpret_cast<LPARAM>(&find));
  // Start's and the flyouts' windows sit in shell z-bands that EnumWindows may skip: ask each thread.
  if (!find.thread || (wcscmp(find.cls, L"(thread given)") != 0 && wcscmp(find.cls, L"Windows.UI.Core.CoreWindow") != 0 && wcscmp(find.cls, L"ControlCenterWindow") != 0)) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry{sizeof(entry)};
    for (BOOL ok = Thread32First(snap, &entry); ok; ok = Thread32Next(snap, &entry)) {
      if (entry.th32OwnerProcessID != pid) continue;
      struct Ctx {
        Find* find;
        DWORD thread;
      } ctx{&find, entry.th32ThreadID};
      EnumThreadWindows(
          entry.th32ThreadID,
          [](HWND hwnd, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            wchar_t cls[128] = {};
            GetClassNameW(hwnd, cls, 128);
            const bool xamlWindow =
                wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 || wcscmp(cls, L"ControlCenterWindow") == 0;
            if (xamlWindow || !c->find->thread) {
              c->find->thread = c->thread;
              wcscpy_s(c->find->cls, cls);
            }
            return xamlWindow ? FALSE : TRUE;
          },
          reinterpret_cast<LPARAM>(&ctx));
      if (wcscmp(find.cls, L"Windows.UI.Core.CoreWindow") == 0 || wcscmp(find.cls, L"ControlCenterWindow") == 0) break;
    }
    CloseHandle(snap);
  }
  if (!find.thread) {
    wprintf(L"no window found in pid %lu\n", pid);
    return 1;
  }
  HMODULE dll = LoadLibraryW(target.c_str());
  const auto proc = dll ? reinterpret_cast<HOOKPROC>(GetProcAddress(dll, "ProbeHook")) : nullptr;
  if (!proc) {
    wprintf(L"loading the probe failed (%lu)\n", GetLastError());
    return 1;
  }
  HHOOK hook = SetWindowsHookExW(WH_GETMESSAGE, proc, dll, find.thread);
  wprintf(L"hook on thread %lu (window class %s): %s (%lu)\n", find.thread, find.cls, hook ? L"set" : L"failed",
          hook ? 0 : GetLastError());
  if (!hook) return 1;
  PostThreadMessageW(find.thread, WM_NULL, 0, 0);  // the hook runs when the thread next reads a message
  Sleep(8000);
  UnhookWindowsHookEx(hook);
  return 0;
}
