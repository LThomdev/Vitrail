#include "app.h"

#include <shellapi.h>
#include <windowsx.h>

#include "icon.h"
#include "log.h"
#include "paths.h"
#include "settings.h"

namespace vitrail {
namespace {

constexpr UINT kTrayId = 1;
constexpr int kKillSwitchHotkeyId = 1;

enum MenuId : UINT {
  IDM_SAFE_MODE = 100,
  IDM_OPEN_DATA,
  IDM_KILL_SWITCH,
  IDM_QUIT,
};

enum class SafeReason { None, Setting, CommandLine, ShiftKey };

const wchar_t* SafeReasonText(SafeReason reason) {
  switch (reason) {
    case SafeReason::Setting: return L"turned on in the tray menu";
    case SafeReason::CommandLine: return L"started with --safe";
    case SafeReason::ShiftKey: return L"Shift was held at startup";
    case SafeReason::None: break;
  }
  return L"off";
}

struct LaunchOptions {
  bool safe = false;
  bool quit = false;
  bool kill = false;
};

LaunchOptions ParseCommandLine() {
  LaunchOptions opts;
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argv) return opts;
  for (int i = 1; i < argc; ++i) {
    if (_wcsicmp(argv[i], L"--safe") == 0) opts.safe = true;
    else if (_wcsicmp(argv[i], L"--quit") == 0) opts.quit = true;
    else if (_wcsicmp(argv[i], L"--kill") == 0) opts.kill = true;
  }
  LocalFree(argv);
  return opts;
}

bool IsWindows11() {
  using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  const auto rtlGetVersion =
      reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
  if (!rtlGetVersion) return false;
  OSVERSIONINFOW vi{};
  vi.dwOSVersionInfoSize = sizeof(vi);
  if (rtlGetVersion(&vi) != 0) return false;
  return vi.dwMajorVersion > 10 || (vi.dwMajorVersion == 10 && vi.dwBuildNumber >= 22000);
}

std::wstring HotkeyText(UINT modifiers, UINT key) {
  std::wstring text;
  if (modifiers & MOD_CONTROL) text += L"Ctrl+";
  if (modifiers & MOD_ALT) text += L"Alt+";
  if (modifiers & MOD_SHIFT) text += L"Shift+";
  if (modifiers & MOD_WIN) text += L"Win+";
  wchar_t name[64] = {};
  const LONG scanCode = static_cast<LONG>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16;
  if (GetKeyNameTextW(scanCode, name, 64) > 0) {
    text += name;
  } else {
    text += L"key " + std::to_wstring(key);
  }
  return text;
}

class App {
 public:
  int Run(HINSTANCE instance, const LaunchOptions& opts);

 private:
  static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);

  void AddTrayIcon();
  void RemoveTrayIcon();
  void UpdateTrayTip();
  void FillTip(NOTIFYICONDATAW& nid) const;
  void Notify(const wchar_t* title, const wchar_t* text);
  void ShowTrayMenu(POINT pt);
  void RegisterKillSwitch();
  void SetSafeMode(bool on, SafeReason reason);
  void KillSwitch();
  void Quit();

  HINSTANCE instance_ = nullptr;
  HWND hwnd_ = nullptr;
  HICON icon_ = nullptr;
  UINT taskbarCreatedMsg_ = 0;
  Settings settings_;
  bool safe_ = false;
  SafeReason safeReason_ = SafeReason::None;
  bool hotkeyRegistered_ = false;
  bool trayAdded_ = false;
};

int App::Run(HINSTANCE instance, const LaunchOptions& opts) {
  instance_ = instance;
  settings_ = Settings::Load();

  // Decide on safe mode before anything could touch the shell.
  if (opts.safe) {
    SetSafeMode(true, SafeReason::CommandLine);
  } else if (GetAsyncKeyState(VK_SHIFT) & 0x8000) {
    SetSafeMode(true, SafeReason::ShiftKey);
  } else if (settings_.safeMode) {
    SetSafeMode(true, SafeReason::Setting);
  }
  Log(L"Vitrail %s starting. Safe mode: %s.", kAppVersion, safe_ ? SafeReasonText(safeReason_) : L"off");

  // Explorer broadcasts this when it (re)creates the taskbar, for example after a crash or restart.
  taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = StaticWndProc;
  wc.hInstance = instance;
  wc.lpszClassName = kMainWindowClass;
  if (!RegisterClassExW(&wc)) {
    Log(L"RegisterClassEx failed: %lu", GetLastError());
    return 1;
  }
  // A hidden top-level window (not message-only) so it receives the TaskbarCreated broadcast.
  if (!CreateWindowExW(WS_EX_TOOLWINDOW, kMainWindowClass, kAppName, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                       instance, this)) {
    Log(L"CreateWindowEx failed: %lu", GetLastError());
    return 1;
  }
  ChangeWindowMessageFilterEx(hwnd_, taskbarCreatedMsg_, MSGFLT_ALLOW, nullptr);

  icon_ = CreateAppIcon(GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem()));
  AddTrayIcon();
  RegisterKillSwitch();

  std::wstring startupNote;
  if (safe_ && safeReason_ != SafeReason::Setting) {
    startupNote = L"Safe mode: ";
    startupNote += SafeReasonText(safeReason_);
    startupNote += L". No shell changes will be made.";
  }
  if (!hotkeyRegistered_) {
    if (!startupNote.empty()) startupNote += L"\n";
    startupNote += L"The kill switch hotkey " + HotkeyText(settings_.killModifiers, settings_.killKey) +
                   L" is used by another app. Use the tray menu instead.";
  }
  if (!startupNote.empty()) Notify(L"Vitrail", startupNote.c_str());

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  if (icon_) DestroyIcon(icon_);
  Log(L"Vitrail exited.");
  return 0;
}

LRESULT CALLBACK App::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  App* self = nullptr;
  if (msg == WM_NCCREATE) {
    self = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  } else {
    self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  }
  return self ? self->WndProc(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT App::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == taskbarCreatedMsg_ && taskbarCreatedMsg_ != 0) {
    Log(L"TaskbarCreated received (Explorer started or restarted). Re-adding the tray icon.");
    AddTrayIcon();
    return 0;
  }

  switch (msg) {
    case WM_VITRAIL_TRAY:
      switch (LOWORD(lp)) {
        case WM_CONTEXTMENU:
        case NIN_SELECT:
        case NIN_KEYSELECT:
          ShowTrayMenu({GET_X_LPARAM(wp), GET_Y_LPARAM(wp)});
          break;
      }
      return 0;

    case WM_VITRAIL_COMMAND:
      switch (static_cast<RemoteCommand>(wp)) {
        case RemoteCommand::AlreadyRunning:
          Notify(L"Vitrail is already running", L"Use the Vitrail tray icon to change settings or quit.");
          break;
        case RemoteCommand::Quit:
          Log(L"Quit requested from the command line.");
          Quit();
          break;
        case RemoteCommand::KillSwitch:
          Log(L"Kill switch requested from the command line.");
          KillSwitch();
          break;
      }
      return 0;

    case WM_HOTKEY:
      if (wp == kKillSwitchHotkeyId) {
        Log(L"Kill switch hotkey pressed.");
        KillSwitch();
      }
      return 0;

    case WM_COMMAND:
      switch (LOWORD(wp)) {
        case IDM_SAFE_MODE: {
          const bool on = !safe_;
          settings_.safeMode = on;
          settings_.Save();
          SetSafeMode(on, SafeReason::Setting);
          Log(L"Safe mode turned %s from the tray menu.", on ? L"on" : L"off");
          break;
        }
        case IDM_OPEN_DATA:
          ShellExecuteW(hwnd_, L"open", DataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          break;
        case IDM_KILL_SWITCH:
          Log(L"Kill switch chosen from the tray menu.");
          KillSwitch();
          break;
        case IDM_QUIT:
          Log(L"Quit chosen from the tray menu.");
          Quit();
          break;
      }
      return 0;

    case WM_ENDSESSION:
      if (wp) Log(L"Windows session is ending.");
      return 0;

    case WM_DESTROY:
      if (hotkeyRegistered_) UnregisterHotKey(hwnd_, kKillSwitchHotkeyId);
      RemoveTrayIcon();
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

void App::FillTip(NOTIFYICONDATAW& nid) const {
  wcscpy_s(nid.szTip, safe_ ? L"Vitrail (safe mode)" : L"Vitrail");
}

void App::AddTrayIcon() {
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = hwnd_;
  nid.uID = kTrayId;
  // After an Explorer restart the old icon is gone, but if TaskbarCreated was broadcast while
  // Explorer kept running, the icon still exists. Removing it first handles both cases.
  Shell_NotifyIconW(NIM_DELETE, &nid);

  nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
  nid.uCallbackMessage = WM_VITRAIL_TRAY;
  nid.hIcon = icon_;
  FillTip(nid);
  trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
  if (!trayAdded_) {
    // Explorer may not be ready yet (early at sign-in). TaskbarCreated will arrive when it is.
    Log(L"Adding the tray icon failed (%lu); waiting for TaskbarCreated.", GetLastError());
    return;
  }
  nid.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &nid);
  Log(L"Tray icon added.");
}

void App::RemoveTrayIcon() {
  if (!trayAdded_) return;
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = hwnd_;
  nid.uID = kTrayId;
  Shell_NotifyIconW(NIM_DELETE, &nid);
  trayAdded_ = false;
}

void App::UpdateTrayTip() {
  if (!trayAdded_) return;
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = hwnd_;
  nid.uID = kTrayId;
  nid.uFlags = NIF_TIP | NIF_SHOWTIP;
  FillTip(nid);
  Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void App::Notify(const wchar_t* title, const wchar_t* text) {
  Log(L"Notification: %s: %s", title, text);
  if (!trayAdded_) return;
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = hwnd_;
  nid.uID = kTrayId;
  nid.uFlags = NIF_INFO;
  wcsncpy_s(nid.szInfoTitle, title, _TRUNCATE);
  wcsncpy_s(nid.szInfo, text, _TRUNCATE);
  nid.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
  Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void App::ShowTrayMenu(POINT pt) {
  HMENU menu = CreatePopupMenu();
  if (!menu) return;
  const std::wstring title = std::wstring(kAppName) + L" " + kAppVersion;
  AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, title.c_str());
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING | (safe_ ? MF_CHECKED : MF_UNCHECKED), IDM_SAFE_MODE, L"Safe mode (no shell changes)");
  AppendMenuW(menu, MF_STRING, IDM_OPEN_DATA, L"Open data folder");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  const std::wstring kill =
      L"Kill switch: restore shell and quit\t" + HotkeyText(settings_.killModifiers, settings_.killKey);
  AppendMenuW(menu, MF_STRING, IDM_KILL_SWITCH, kill.c_str());
  AppendMenuW(menu, MF_STRING, IDM_QUIT, L"Quit");

  // Required so the menu closes when the user clicks elsewhere.
  SetForegroundWindow(hwnd_);
  const UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
  TrackPopupMenuEx(menu, align | TPM_BOTTOMALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, hwnd_, nullptr);
  PostMessageW(hwnd_, WM_NULL, 0, 0);
  DestroyMenu(menu);
}

void App::RegisterKillSwitch() {
  hotkeyRegistered_ =
      RegisterHotKey(hwnd_, kKillSwitchHotkeyId, settings_.killModifiers | MOD_NOREPEAT, settings_.killKey) != FALSE;
  if (hotkeyRegistered_) {
    Log(L"Kill switch hotkey registered: %s.", HotkeyText(settings_.killModifiers, settings_.killKey).c_str());
  } else {
    Log(L"Kill switch hotkey %s could not be registered (%lu).",
        HotkeyText(settings_.killModifiers, settings_.killKey).c_str(), GetLastError());
  }
}

void App::SetSafeMode(bool on, SafeReason reason) {
  safe_ = on;
  safeReason_ = on ? reason : SafeReason::None;
  UpdateTrayTip();
}

void App::KillSwitch() {
  // The kill switch must work even when something is wrong, so it does the minimum and exits.
  Log(L"Kill switch: exiting.");
  Quit();
}

void App::Quit() {
  if (hwnd_) DestroyWindow(hwnd_);
}

}  // namespace

int RunApp(HINSTANCE instance) {
  const LaunchOptions opts = ParseCommandLine();

  if (opts.quit || opts.kill) {
    if (HWND running = FindWindowW(kMainWindowClass, nullptr)) {
      const auto cmd = opts.kill ? RemoteCommand::KillSwitch : RemoteCommand::Quit;
      PostMessageW(running, WM_VITRAIL_COMMAND, static_cast<WPARAM>(cmd), 0);
    }
    return 0;
  }

  if (!IsWindows11()) {
    MessageBoxW(nullptr, L"Vitrail needs Windows 11.", kAppName, MB_OK | MB_ICONERROR);
    return 1;
  }

  HANDLE mutex = CreateMutexW(nullptr, FALSE, kInstanceMutex);
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    if (HWND running = FindWindowW(kMainWindowClass, nullptr)) {
      PostMessageW(running, WM_VITRAIL_COMMAND, static_cast<WPARAM>(RemoteCommand::AlreadyRunning), 0);
    }
    CloseHandle(mutex);
    return 0;
  }

  App app;
  const int rc = app.Run(instance, opts);
  if (mutex) CloseHandle(mutex);
  return rc;
}

}  // namespace vitrail
