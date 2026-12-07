#include "flyouts.h"

#include <tlhelp32.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "../shared/glass_settings.h"
#include "../shared/log.h"
#include "../shared/protocol.h"
#include "embedded.h"

namespace vitrail {
namespace {

constexpr ULONGLONG kCrashWindowMs = 5 * 60 * 1000;
constexpr ULONGLONG kExplorerRestartMs = 20 * 1000;  // exits this close to an Explorer restart don't count
constexpr UINT kRetryDelayMs = 10000;
constexpr UINT kSlowRetryDelayMs = 60000;  // after kMaxRetries, while the process isn't there at all
constexpr int kMaxRetries = 6;

DWORD FindProcess(const wchar_t* exe) {
  DWORD pid = 0;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return 0;
  PROCESSENTRY32W entry{sizeof(entry)};
  DWORD session = 0;
  ProcessIdToSessionId(GetCurrentProcessId(), &session);
  for (BOOL ok = Process32FirstW(snap, &entry); ok; ok = Process32NextW(snap, &entry)) {
    DWORD theirs = 0;
    if (_wcsicmp(entry.szExeFile, exe) == 0 && ProcessIdToSessionId(entry.th32ProcessID, &theirs) && theirs == session) {
      pid = entry.th32ProcessID;
      break;
    }
  }
  CloseHandle(snap);
  return pid;
}

// The DLL's control windows in that process (one per XAML thread).
std::vector<HWND> ShellWindows(DWORD pid) {
  std::vector<HWND> windows;
  for (HWND w = FindWindowExW(HWND_MESSAGE, nullptr, kShellWindowClass, nullptr); w;
       w = FindWindowExW(HWND_MESSAGE, w, kShellWindowClass, nullptr)) {
    DWORD owner = 0;
    GetWindowThreadProcessId(w, &owner);
    if (owner == pid) windows.push_back(w);
  }
  return windows;
}

// Sends to every control window in the process. True if all answered.
bool SendAll(DWORD pid, UINT msg, WPARAM wp, DWORD timeoutMs) {
  bool all = true;
  for (HWND w : ShellWindows(pid)) {
    DWORD_PTR result = 0;
    if (!SendMessageTimeoutW(w, msg, wp, 0, SMTO_ABORTIFHUNG, timeoutMs, &result) || result != 1) all = false;
  }
  return all;
}

struct LoadJob {
  HWND notify;
  size_t part;
  DWORD pid;
};

// Helper thread: hooks the target's GUI threads, which makes Windows load the DLL into it, and waits
// for the DLL to report in. Then removes the hooks (the DLL keeps itself loaded).
DWORD WINAPI LoadThread(LPVOID param) {
  std::unique_ptr<LoadJob> job(static_cast<LoadJob*>(param));
  bool reported = false;
  // Mapped only to point the hook at; its code runs in the target, never here.
  const std::wstring path = ExtractDll(EmbeddedDll::Shell);
  HMODULE dll = path.empty() ? nullptr : LoadLibraryExW(path.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
  const auto proc = dll ? reinterpret_cast<HOOKPROC>(GetProcAddress(dll, kShellHookExport)) : nullptr;
  if (!proc) {
    if (!path.empty()) Log(L"Could not open %s (%lu).", path.c_str(), GetLastError());
  } else {
    std::vector<HHOOK> hooks;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry{sizeof(entry)};
    for (BOOL ok = Thread32First(snap, &entry); ok; ok = Thread32Next(snap, &entry)) {
      if (entry.th32OwnerProcessID != job->pid) continue;
      GUITHREADINFO gui{sizeof(gui)};
      if (!GetGUIThreadInfo(entry.th32ThreadID, &gui)) continue;  // no message queue
      if (HHOOK hook = SetWindowsHookExW(WH_GETMESSAGE, proc, dll, entry.th32ThreadID)) {
        hooks.push_back(hook);
        PostThreadMessageW(entry.th32ThreadID, WM_NULL, 0, 0);  // the hook runs when it reads a message
      }
    }
    CloseHandle(snap);
    for (int i = 0; i < 50 && !hooks.empty(); ++i) {
      Sleep(100);
      if (!ShellWindows(job->pid).empty()) {
        reported = true;
        Sleep(300);  // other XAML threads of the process
        break;
      }
    }
    for (HHOOK hook : hooks) UnhookWindowsHookEx(hook);
    Log(L"Loading VitrailShell.dll into pid %lu: %zu thread(s) hooked, %s.", job->pid, hooks.size(),
        reported ? L"it reported in" : L"no answer");
  }
  if (dll) FreeLibrary(dll);
  PostMessageW(job->notify, WM_VITRAIL_FLYOUT_LOADED, job->part, reported ? 1 : 0);
  return 0;
}

}  // namespace

FlyoutStyler::FlyoutStyler(HWND notify, UINT_PTR timerId) : notify_(notify), timerId_(timerId) {
  targets_[0].exe = L"StartMenuExperienceHost.exe";
  targets_[0].name = L"Start";
  targets_[1].exe = L"ShellHost.exe";
  targets_[1].name = L"Quick Settings";
  for (size_t i = 0; i < targets_.size(); ++i) waitContexts_[i] = {this, i};
}

FlyoutStyler::~FlyoutStyler() {
  KillTimer(notify_, timerId_);
  for (auto& target : targets_) StopWatching(target);
}

void FlyoutStyler::Apply(const GlassSettings& glass) {
  targets_[0].wanted = glass.startGlass;
  targets_[1].wanted = glass.quickSettingsGlass;
  UINT retry = 0;  // ms, 0 = no need
  for (size_t i = 0; i < targets_.size(); ++i) {
    Target& t = targets_[i];
    const bool want = t.wanted && !t.guardOff;
    const DWORD pid = FindProcess(t.exe);
    if (!pid) {
      // Usually Windows is just starting it. If it stays away, look only now and then.
      if (want) {
        const UINT delay = t.retries < kMaxRetries ? kRetryDelayMs : kSlowRetryDelayMs;
        t.retries = std::min(t.retries + 1, kMaxRetries);
        retry = retry ? std::min(retry, delay) : delay;
      }
      continue;
    }
    if (pid != t.pid) {
      Watch(i, pid);
      t.retries = 0;
    }
    if (!ShellWindows(pid).empty()) {
      const bool answered = SendAll(pid, want ? WM_TAP_ATTACH : WM_TAP_DETACH, GetCurrentProcessId(), 2000);
      if (want && !t.styled) Log(L"Glass on %s%s.", t.name, answered ? L"" : L" (it did not answer)");
      t.styled = want;
      t.retries = 0;
      continue;
    }
    if (!want || t.loading) continue;
    t.loading = true;
    auto* job = new LoadJob{notify_, i, pid};
    if (HANDLE thread = CreateThread(nullptr, 0, LoadThread, job, 0, nullptr)) {
      CloseHandle(thread);
    } else {
      delete job;
      t.loading = false;
    }
  }
  if (retry) SetTimer(notify_, timerId_, retry, nullptr);
}

void FlyoutStyler::OnLoaded(WPARAM part, LPARAM reported, bool attach) {
  if (part >= targets_.size()) return;
  Target& t = targets_[part];
  t.loading = false;
  if (!attach) return;  // a DLL that was never attached changes nothing
  if (reported) {
    Apply(GlassSettings::Load());  // finds its control windows now and attaches
    return;
  }
  // Its XAML may not exist yet (the process just started): try again a little later.
  if (++t.retries <= kMaxRetries) {
    Log(L"%s: no XAML thread found yet. Trying again in %u s (%d of %d).", t.name, kRetryDelayMs / 1000, t.retries,
        kMaxRetries);
    SetTimer(notify_, timerId_, kRetryDelayMs, nullptr);
  } else {
    Log(L"%s: gave up loading the glass. It will be tried again when settings change or Vitrail restarts.", t.name);
  }
}

void FlyoutStyler::OnTimer() {
  KillTimer(notify_, timerId_);
  Apply(GlassSettings::Load());
}

bool FlyoutStyler::Restore(DWORD timeoutMs) {
  KillTimer(notify_, timerId_);
  bool all = true;
  for (auto& t : targets_) {
    if (t.pid && !SendAll(t.pid, WM_TAP_DETACH, 0, timeoutMs)) all = false;
    t.styled = false;
  }
  return all;
}

void FlyoutStyler::Unload(DWORD timeoutMs) {
  KillTimer(notify_, timerId_);
  for (auto& t : targets_) {
    const DWORD pid = t.pid ? t.pid : FindProcess(t.exe);
    if (!pid || ShellWindows(pid).empty()) continue;
    t.styled = false;
    StopWatching(t);
    if (SendAll(pid, WM_TAP_UNLOAD, 0, timeoutMs)) continue;
    Log(L"Kill switch: %s did not answer. Ending its process; Windows starts it again as it was.", t.name);
    if (HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) {
      TerminateProcess(process, 1);
      CloseHandle(process);
    }
  }
}

const wchar_t* FlyoutStyler::OnExited(WPARAM part) {
  if (part >= targets_.size()) return nullptr;
  Target& t = targets_[part];
  StopWatching(t);
  const wchar_t* tripped = nullptr;
  const ULONGLONG now = GetTickCount64();
  const bool explorer = explorerRestartAt_ && now - explorerRestartAt_ < kExplorerRestartMs;
  if (t.styled && explorer) {
    Log(L"%s's process exited with Explorer. Putting the glass on its new one.", t.name);
  } else if (t.styled) {
    if (t.lastStyledExit && now - t.lastStyledExit < kCrashWindowMs) {
      t.guardOff = true;
      tripped = t.name;
      Log(L"%s restarted twice within 5 minutes with the glass on. No glass on it until Vitrail restarts.",
          t.name);
    } else {
      Log(L"%s's process exited. Putting the glass on its new one.", t.name);
    }
    t.lastStyledExit = now;
  }
  t.styled = false;
  t.retries = 0;
  if (t.wanted && !t.guardOff) SetTimer(notify_, timerId_, 3000, nullptr);  // Windows starts a new one
  return tripped;
}

void FlyoutStyler::NoteExplorerRestart() {
  const ULONGLONG now = GetTickCount64();
  explorerRestartAt_ = now;
  // An exit just before Explorer's new taskbar appeared went with Explorer too.
  for (auto& t : targets_) {
    if (t.lastStyledExit && now - t.lastStyledExit < kExplorerRestartMs) t.lastStyledExit = 0;
  }
}

void FlyoutStyler::Watch(size_t part, DWORD pid) {
  Target& t = targets_[part];
  StopWatching(t);
  t.pid = pid;
  t.process = OpenProcess(SYNCHRONIZE, FALSE, pid);
  if (!t.process || !RegisterWaitForSingleObject(&t.wait, t.process, OnProcessExited, &waitContexts_[part], INFINITE,
                                                 WT_EXECUTEONLYONCE)) {
    Log(L"Could not watch %s (pid %lu): %lu.", t.name, pid, GetLastError());
  }
}

void FlyoutStyler::StopWatching(Target& t) {
  if (t.wait) {
    UnregisterWaitEx(t.wait, INVALID_HANDLE_VALUE);
    t.wait = nullptr;
  }
  if (t.process) {
    CloseHandle(t.process);
    t.process = nullptr;
  }
  t.pid = 0;
}

VOID CALLBACK FlyoutStyler::OnProcessExited(PVOID context, BOOLEAN) {
  const auto* wait = static_cast<WaitContext*>(context);
  PostMessageW(wait->self->notify_, WM_VITRAIL_FLYOUT_EXITED, wait->part, 0);
}

}  // namespace vitrail
