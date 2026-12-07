#include "app.h"

#include <appmodel.h>
#include <shellapi.h>
#include <windowsx.h>

#include <memory>

#include "../shared/glass_settings.h"
#include "../shared/log.h"
#include "../shared/paths.h"
#include "../shared/protocol.h"
#include "clipboard/clip_widget.h"
#include "flyouts.h"
#include "fullscreen_bar.h"
#include "icon.h"
#include "media/media_widget.h"
#include "monitor/monitor_widget.h"
#include "settings.h"
#include "settings_window.h"
#include "shell.h"
#include "ui/taskbar_tracker.h"

namespace vitrail {
namespace {

constexpr UINT kTrayId = 1;
constexpr int kKillSwitchHotkeyId = 1;
constexpr UINT_PTR kReapplyTimer = 1;
constexpr UINT_PTR kSettingsTimer = 2;
constexpr UINT_PTR kThemeTimer = 3;
constexpr UINT_PTR kFlyoutTimer = 4;  // FlyoutStyler's own

enum MenuId : UINT {
  IDM_SAFE_MODE = 100,
  IDM_GLASS_SETTINGS,
  IDM_OPEN_DATA,
  IDM_KILL_SWITCH,
  IDM_QUIT,
  IDM_RESTART_EXPLORER,
  IDM_EDIT_INI,
};

enum class SafeReason { None, Setting, CommandLine, ShiftKey, CrashGuard };

const wchar_t* SafeReasonText(SafeReason reason) {
  switch (reason) {
    case SafeReason::Setting: return L"turned on in the tray menu";
    case SafeReason::CommandLine: return L"started with --safe";
    case SafeReason::ShiftKey: return L"Shift was held at startup";
    case SafeReason::CrashGuard: return L"Explorer restarted twice within 5 minutes while restyled";
    case SafeReason::None: break;
  }
  return L"off";
}

struct LaunchOptions {
  bool safe = false;
  bool quit = false;
  bool kill = false;
  bool shellOn = false;
  bool shellOff = false;
  bool dumpTree = false;
  bool restartExplorer = false;
  bool settingsWindow = false;  // --settings: run as the settings window
  DWORD injectFor = 0;  // --inject <hostPid>: run as the injection helper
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
    else if (_wcsicmp(argv[i], L"--shell-on") == 0) opts.shellOn = true;
    else if (_wcsicmp(argv[i], L"--shell-off") == 0) opts.shellOff = true;
    else if (_wcsicmp(argv[i], L"--dump-tree") == 0) opts.dumpTree = true;
    else if (_wcsicmp(argv[i], L"--restart-explorer") == 0) opts.restartExplorer = true;
    else if (_wcsicmp(argv[i], L"--settings") == 0) opts.settingsWindow = true;
    else if (_wcsicmp(argv[i], L"--inject") == 0 && i + 1 < argc) opts.injectFor = wcstoul(argv[++i], nullptr, 10);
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
  void OnTaskbarCreated();
  void OnExplorerRestarted();
  void OnShellDone(HRESULT hr);
  void KillSwitch();
  void Quit();

  void OnSettingsFileChanged();
  void UpdateWidgets(const GlassSettings& glass);  // brings all three in line with settings.ini
  void UpdateMonitor(const GlassSettings& glass);
  void UpdateMedia(const GlassSettings& glass);
  void UpdateClipboard(const GlassSettings& glass);
  void PositionWidgets();
  void UpdateHoles(bool all = false);
  void UpdateFullscreenBar();
  void OpenSettingsWindow();
  void CloseSettingsWindow();

  std::unique_ptr<ShellStyler> styler_;
  std::unique_ptr<FlyoutStyler> flyouts_;  // the glass on Start and Quick Settings
  std::unique_ptr<ui::TaskbarTracker> tracker_;  // shared by the widgets (one per process)
  std::unique_ptr<FullscreenBar> fullscreenBar_;
  std::unique_ptr<monitor::MonitorWidget> monitor_;
  std::unique_ptr<media::MediaWidget> media_;
  std::unique_ptr<clipboard::ClipWidget> clipboard_;
  RECT holes_[kBarHoles]{};  // where the DLL was told that the pills are
  int widgetsEdge_ = -1;  // where the Widgets pill ends (from VitrailTap.dll), -1 = not known
  FILETIME settingsWriteTime_{};
  bool shellApplied_ = false;  // the DLL confirmed it is running in the current explorer.exe
  HINSTANCE instance_ = nullptr;
  HWND hwnd_ = nullptr;
  HICON icon_ = nullptr;
  UINT taskbarCreatedMsg_ = 0;
  Settings settings_;
  bool safe_ = false;
  SafeReason safeReason_ = SafeReason::None;
  bool hotkeyRegistered_ = false;
  bool trayAdded_ = false;
  bool explorerRestartRequested_ = false;  // the next TaskbarCreated is our own restart, not a crash
  int injectRetries_ = 0;                  // retries while Explorer is still starting (XAML not loaded yet)
};

int App::Run(HINSTANCE instance, const LaunchOptions& opts) {
  instance_ = instance;
  GlassSettings::WriteDefaultsIfMissing();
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

  styler_ = std::make_unique<ShellStyler>(hwnd_);
  if (!safe_) styler_->Apply();
  flyouts_ = std::make_unique<FlyoutStyler>(hwnd_, kFlyoutTimer);
  const auto glass = GlassSettings::Load();
  if (!safe_) flyouts_->Apply(glass);

  // Widgets are Vitrail's own windows, so they run in safe mode too.
  monitor::MonitorSettings::WriteDefaultsIfMissing();
  media::MediaSettings::WriteDefaultsIfMissing();
  clipboard::ClipboardSettings::WriteDefaultsIfMissing();
  tracker_ = std::make_unique<ui::TaskbarTracker>([this] { PositionWidgets(); });
  fullscreenBar_ = std::make_unique<FullscreenBar>(
      *tracker_,
      [this](BarOverFullscreen mode) {
        if (styler_) styler_->Post(WM_TAP_RAISE, static_cast<WPARAM>(mode), 0);
      },
      [this] { PositionWidgets(); });
  UpdateWidgets(glass);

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
  if (clipboard_ && !clipboard_->HotkeyOk()) {
    const auto clip = clipboard::ClipboardSettings::Load();
    if (!startupNote.empty()) startupNote += L"\n";
    startupNote += L"The clipboard hotkey " + HotkeyText(clip.hotkeyModifiers, clip.hotkeyKey) +
                   L" is used by another app. Choose another in settings.ini.";
  }
  if (!startupNote.empty()) Notify(L"Vitrail", startupNote.c_str());

  ApplyStartWithWindows(settings_.startWithWindows);
  if (!settings_.startInTray) OpenSettingsWindow();

  // Watch the data folder so edits to settings.ini apply as soon as the file is saved. The wait costs
  // nothing while idle.
  HANDLE change = FindFirstChangeNotificationW(DataDir().c_str(), FALSE, FILE_NOTIFY_CHANGE_LAST_WRITE);
  WIN32_FILE_ATTRIBUTE_DATA info{};
  if (GetFileAttributesExW(DataFile(L"settings.ini").c_str(), GetFileExInfoStandard, &info)) {
    settingsWriteTime_ = info.ftLastWriteTime;
  }
  bool running = true;
  while (running) {
    const DWORD count = change != INVALID_HANDLE_VALUE ? 1 : 0;
    const DWORD wait = MsgWaitForMultipleObjectsEx(count, &change, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (count && wait == WAIT_OBJECT_0) {
      FindNextChangeNotification(change);
      SetTimer(hwnd_, kSettingsTimer, 300, nullptr);  // let the editor finish writing
      continue;
    }
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) {
        running = false;
        break;
      }
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
  if (change != INVALID_HANDLE_VALUE) FindCloseChangeNotification(change);

  fullscreenBar_.reset();
  clipboard_.reset();
  media_.reset();
  monitor_.reset();
  tracker_.reset();
  flyouts_.reset();
  styler_.reset();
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
    OnTaskbarCreated();
    widgetsEdge_ = -1;  // the new Explorer's DLL reports it again
    if (media_) media_->SetWidgetsEdge(-1);
    if (tracker_) tracker_->Reattach();
    return 0;
  }

  switch (msg) {
    case WM_VITRAIL_WIDGETS_EDGE:
      widgetsEdge_ = static_cast<int>(wp);
      if (media_) media_->SetWidgetsEdge(widgetsEdge_);
      UpdateHoles();
      return 0;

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
          Log(L"A second copy was started: Vitrail is already running. Opening the settings window.");
          OpenSettingsWindow();
          break;
        case RemoteCommand::SettingsChanged:
          KillTimer(hwnd_, kSettingsTimer);
          OnSettingsFileChanged();
          break;
        case RemoteCommand::ClearClipboard:
          if (clipboard_) {
            clipboard_->ClearAll();
          } else {
            clipboard::ClipStore::DeleteAll();
            Log(L"Clipboard: the whole history deleted.");
          }
          break;
        case RemoteCommand::Quit:
          Log(L"Quit requested from the command line.");
          Quit();
          break;
        case RemoteCommand::KillSwitch:
          Log(L"Kill switch requested from the command line.");
          KillSwitch();
          break;
        case RemoteCommand::ShellOff:
          Log(L"Shell styling turned off from the command line.");
          SetSafeMode(true, SafeReason::CommandLine);
          break;
        case RemoteCommand::ShellOn:
          Log(L"Shell styling turned on from the command line.");
          ResetExplorerRestarts();
          if (settings_.safeMode) {  // also clears a safe mode the crash guard saved
            settings_.safeMode = false;
            settings_.Save();
          }
          SetSafeMode(false, SafeReason::None);
          break;
        case RemoteCommand::RestartExplorer:
          PostMessageW(hwnd_, WM_COMMAND, IDM_RESTART_EXPLORER, 0);
          break;
        case RemoteCommand::DumpTree:
          Log(L"Tree dump %s.", styler_ && styler_->Dump() ? L"written" : L"failed (styling not active)");
          break;
      }
      return 0;

    case WM_VITRAIL_SHELL_DONE:
      OnShellDone(static_cast<HRESULT>(wp));
      return 0;

    case WM_VITRAIL_FLYOUT_LOADED:
      if (flyouts_) flyouts_->OnLoaded(wp, lp, !safe_);  // safe mode may have come on while it was loading
      return 0;

    case WM_VITRAIL_FLYOUT_EXITED:
      if (flyouts_) {
        if (const wchar_t* part = flyouts_->OnExited(wp)) {
          const std::wstring text = std::wstring(part) +
                                    L" restarted twice within 5 minutes with the glass on, so it is left as it is "
                                    L"until Vitrail restarts.";
          Notify(L"Vitrail", text.c_str());
        }
      }
      return 0;

    case WM_TIMER:
      if (wp == kReapplyTimer) {
        KillTimer(hwnd_, kReapplyTimer);
        if (!safe_ && styler_) styler_->Apply();
      } else if (wp == kFlyoutTimer) {
        if (flyouts_ && !safe_) flyouts_->OnTimer();
        else KillTimer(hwnd_, kFlyoutTimer);
      } else if (wp == kSettingsTimer) {
        KillTimer(hwnd_, kSettingsTimer);
        OnSettingsFileChanged();
      } else if (wp == kThemeTimer) {
        KillTimer(hwnd_, kThemeTimer);
        const auto glass = GlassSettings::Load();
        // Start and Quick Settings fall back to a solid colour that follows the light/dark mode.
        if (flyouts_ && !safe_) flyouts_->Apply(glass);
        // The tint can follow the light/dark mode and the accent colour: restyle with the new one.
        if (glass.lightTint || glass.tintSource == GlassSettings::TintSource::Accent) {
          Log(L"Windows theme or accent colour changed. Applying the tint for it.");
          if (styler_ && !safe_) styler_->Reload();
          UpdateWidgets(glass);
        }
      }
      return 0;

    case WM_SETTINGCHANGE:
      if (lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0) {
        SetTimer(hwnd_, kThemeTimer, 500, nullptr);
      }
      return 0;

    case WM_DWMCOLORIZATIONCOLORCHANGED:
      SetTimer(hwnd_, kThemeTimer, 500, nullptr);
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
          if (!on) ResetExplorerRestarts();
          SetSafeMode(on, SafeReason::Setting);
          Log(L"Safe mode turned %s from the tray menu.", on ? L"on" : L"off");
          break;
        }
        case IDM_GLASS_SETTINGS:
          OpenSettingsWindow();
          break;
        case IDM_EDIT_INI:
          ShellExecuteW(hwnd_, L"open", DataFile(L"settings.ini").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          break;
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
        case IDM_RESTART_EXPLORER:
          Log(L"Restart Explorer requested.");
          KillTimer(hwnd_, kReapplyTimer);
          if (styler_) styler_->Unload(3000);
          if (flyouts_) flyouts_->NoteExplorerRestart();
          shellApplied_ = false;
          UpdateFullscreenBar();
          explorerRestartRequested_ = true;  // set first: TaskbarCreated can arrive during the restart
          if (!RestartExplorer()) explorerRestartRequested_ = false;
          break;
      }
      return 0;

    case WM_ENDSESSION:
      if (wp) {
        Log(L"Windows session is ending.");
        clipboard_.reset();  // saves the history: Windows ends the process without the normal exit
      }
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
  AppendMenuW(menu, MF_STRING, IDM_GLASS_SETTINGS, L"Settings…");
  AppendMenuW(menu, MF_STRING, IDM_EDIT_INI, L"Edit settings.ini");
  AppendMenuW(menu, MF_STRING, IDM_OPEN_DATA, L"Open data folder");
  AppendMenuW(menu, MF_STRING, IDM_RESTART_EXPLORER, L"Restart Explorer");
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
  if (hotkeyRegistered_) UnregisterHotKey(hwnd_, kKillSwitchHotkeyId);
  hotkeyRegistered_ =
      RegisterHotKey(hwnd_, kKillSwitchHotkeyId, settings_.killModifiers | MOD_NOREPEAT, settings_.killKey) != FALSE;
  if (hotkeyRegistered_) {
    Log(L"Kill switch hotkey registered: %s.", HotkeyText(settings_.killModifiers, settings_.killKey).c_str());
  } else {
    const DWORD error = GetLastError();
    Log(L"Kill switch hotkey %s could not be registered (%lu).",
        HotkeyText(settings_.killModifiers, settings_.killKey).c_str(), error);
  }
}

void App::SetSafeMode(bool on, SafeReason reason) {
  const bool changed = on != safe_;
  safe_ = on;
  safeReason_ = on ? reason : SafeReason::None;
  UpdateTrayTip();
  if (!styler_ || !changed) return;  // at startup the styler does not exist yet
  if (on) {
    KillTimer(hwnd_, kReapplyTimer);
    styler_->Restore(3000);
    if (flyouts_) flyouts_->Restore(3000);
    shellApplied_ = false;
    UpdateFullscreenBar();
  } else {
    styler_->Apply();
    if (flyouts_) flyouts_->Apply(GlassSettings::Load());
  }
}

void App::OnSettingsFileChanged() {
  WIN32_FILE_ATTRIBUTE_DATA info{};
  if (!GetFileAttributesExW(DataFile(L"settings.ini").c_str(), GetFileExInfoStandard, &info)) return;
  if (CompareFileTime(&info.ftLastWriteTime, &settingsWriteTime_) == 0) return;  // another file changed
  settingsWriteTime_ = info.ftLastWriteTime;
  Log(L"settings.ini changed. Applying.");
  const auto glass = GlassSettings::Load();
  if (styler_ && !safe_) styler_->Reload();
  if (flyouts_ && !safe_) flyouts_->Apply(glass);
  UpdateWidgets(glass);
  UpdateFullscreenBar();
  const Settings before = settings_;
  settings_ = Settings::Load();
  if (settings_.startWithWindows != before.startWithWindows) ApplyStartWithWindows(settings_.startWithWindows);
  if (settings_.killModifiers != before.killModifiers || settings_.killKey != before.killKey) {
    RegisterKillSwitch();
    if (!hotkeyRegistered_) {
      const std::wstring text = L"The kill switch hotkey " + HotkeyText(settings_.killModifiers, settings_.killKey) +
                                L" is used by another app. Use the tray menu instead.";
      Notify(L"Vitrail", text.c_str());
    }
  }
  if (settings_.safeMode != before.safeMode) {
    Log(L"Safe mode turned %s in settings.ini.", settings_.safeMode ? L"on" : L"off");
    if (!settings_.safeMode) ResetExplorerRestarts();
    SetSafeMode(settings_.safeMode, SafeReason::Setting);
  }
}

// The settings window is its own process (Vitrail.exe --settings), so its UI framework costs nothing
// while it is closed. One at a time: a second request brings the open one to the front.
void App::OpenSettingsWindow() {
  if (HWND open = FindWindowW(kSettingsWindowClass, nullptr)) {
    if (IsIconic(open)) ShowWindow(open, SW_RESTORE);
    SetForegroundWindow(open);
    return;
  }
  wchar_t exe[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring command = std::wstring(L"\"") + exe + L"\" --settings";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    Log(L"Couldn't start the settings window (error %lu).", GetLastError());
    return;
  }
  AllowSetForegroundWindow(pi.dwProcessId);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
}

void App::CloseSettingsWindow() {
  if (HWND open = FindWindowW(kSettingsWindowClass, nullptr)) PostMessageW(open, WM_CLOSE, 0, 0);
}

void App::UpdateWidgets(const GlassSettings& glass) {
  UpdateMonitor(glass);
  UpdateMedia(glass);
  UpdateClipboard(glass);
}

void App::UpdateMonitor(const GlassSettings& glass) {
  const auto settings = monitor::MonitorSettings::Load();
  if (!settings.enabled) {
    if (monitor_) Log(L"System monitor turned off in settings.ini.");
    monitor_.reset();
  } else if (monitor_) {
    monitor_->ApplySettings(settings, glass);
  } else {
    monitor_ = std::make_unique<monitor::MonitorWidget>(settings, glass, *tracker_);
    if (monitor_->Ok()) monitor_->onLayout = [this] { PositionWidgets(); };
    else monitor_.reset();
  }
  PositionWidgets();
}

void App::UpdateMedia(const GlassSettings& glass) {
  const auto settings = media::MediaSettings::Load();
  if (!settings.enabled) {
    if (media_) Log(L"Media widget turned off in settings.ini.");
    media_.reset();
    UpdateHoles();
    return;
  }
  if (media_) {
    media_->ApplySettings(settings, glass);
    return;
  }
  media_ = std::make_unique<media::MediaWidget>(settings, glass, *tracker_);
  if (!media_->Ok()) {
    media_.reset();
    return;
  }
  media_->SetWidgetsEdge(widgetsEdge_);
  media_->onLayout = [this] { UpdateHoles(); };
  PositionWidgets();
}

void App::UpdateClipboard(const GlassSettings& glass) {
  const auto settings = clipboard::ClipboardSettings::Load();
  if (!settings.enabled) {
    if (clipboard_) Log(L"Clipboard history turned off in settings.ini.");
    clipboard_.reset();
  } else if (clipboard_) {
    clipboard_->ApplySettings(settings, glass);
  } else {
    clipboard_ = std::make_unique<clipboard::ClipWidget>(settings, glass, *tracker_);
    if (!clipboard_->Ok()) clipboard_.reset();
  }
  PositionWidgets();
}

// The monitor pill first, leaving room for the clipboard pill on its left. The media pill keeps clear of both: it
// only ever sits further left, so the leftmost of the two is enough.
void App::PositionWidgets() {
  if (monitor_) monitor_->Position(clipboard_ ? clipboard_->SpaceNeeded() : 0);
  RECT monitorPill{}, clipPill{};
  const bool monitorShown = monitor_ && monitor_->PillRect(monitorPill);
  if (clipboard_) clipboard_->Position(monitorShown ? &monitorPill : nullptr);
  const bool clipShown = clipboard_ && clipboard_->PillRect(clipPill);
  const RECT* neighbor = monitorShown ? &monitorPill : nullptr;
  if (clipShown && (!neighbor || clipPill.left < neighbor->left)) neighbor = &clipPill;
  if (media_) media_->Position(neighbor);
  UpdateHoles();
  if (fullscreenBar_) fullscreenBar_->Update();
}

// Tells VitrailTap.dll where the pills are on the taskbar, so that it lets their clicks through.
void App::UpdateHoles(bool all) {
  if (!styler_ || !tracker_) return;
  RECT pills[kBarHoles]{};
  if (monitor_ && !monitor_->PillRect(pills[0])) pills[0] = {};
  if (clipboard_ && !clipboard_->PillRect(pills[1])) pills[1] = {};
  if (media_ && !media_->PillRect(pills[2])) pills[2] = {};
  const RECT& bar = tracker_->Layout().taskbar;
  for (size_t i = 0; i < kBarHoles; ++i) {
    if (!IsRectEmpty(&pills[i])) OffsetRect(&pills[i], -bar.left, -bar.top);
    if (!all && EqualRect(&pills[i], &holes_[i])) continue;
    holes_[i] = pills[i];
    const WPARAM across = static_cast<DWORD>(MAKELONG(pills[i].left, pills[i].right));
    styler_->Post(WM_TAP_HOLE, across | static_cast<WPARAM>(i) << 32, MAKELPARAM(pills[i].top, pills[i].bottom));
  }
}

void App::UpdateFullscreenBar() {
  if (!fullscreenBar_) return;
  fullscreenBar_->SetMode(shellApplied_ ? GlassSettings::Load().fullscreenBar : BarOverFullscreen::Off);
}

void App::OnShellDone(HRESULT hr) {
  if (styler_) styler_->OnHelperDone();
  if (hr == VITRAIL_E_EXPLORER_USED) {
    shellApplied_ = false;
    Notify(L"Vitrail",
           L"The kill switch was used in this Explorer session. Choose Restart Explorer in the tray menu to "
           L"bring the glass back.");
    return;
  }
  if (hr == VITRAIL_E_EXPLORER_EXITED) {
    // Explorer went away while our DLL was loading into it: count it like a restart while styled.
    shellApplied_ = true;
    OnExplorerRestarted();
    return;
  }
  if (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) && !safe_ && injectRetries_ < 15) {
    ++injectRetries_;
    Log(L"Explorer's taskbar is not ready yet. Trying again in 2 seconds (%d of 15).", injectRetries_);
    SetTimer(hwnd_, kReapplyTimer, 2000, nullptr);
    return;
  }
  injectRetries_ = 0;
  if (FAILED(hr)) {
    shellApplied_ = false;
    wchar_t text[160];
    swprintf_s(text, L"Couldn't restyle the taskbar (error 0x%08X). Details are in vitrail.log.",
               static_cast<unsigned>(hr));
    Notify(L"Vitrail", text);
    return;
  }
  shellApplied_ = true;
  Log(L"Taskbar styling DLL connected.");
  // Safe mode may have been switched on while the helper was running.
  if (safe_ && styler_) {
    styler_->Restore(3000);
    shellApplied_ = false;
  }
  UpdateHoles(true);
  UpdateFullscreenBar();
}

void App::OnTaskbarCreated() {
  if (flyouts_) flyouts_->NoteExplorerRestart();
  if (explorerRestartRequested_) {
    explorerRestartRequested_ = false;
    if (safe_ || !styler_) return;
    Log(L"Explorer restarted at the user's request. Applying the taskbar styling in 2 seconds.");
    SetTimer(hwnd_, kReapplyTimer, 2000, nullptr);
    return;
  }
  if (safe_ || !styler_) return;
  if (!shellApplied_) {
    // The glass is wanted but not on yet (for example the first attempt came while Explorer was
    // still starting). A new taskbar is a good moment to try again; it is not a crash.
    if (!styler_->Busy() && !styler_->IsActive()) SetTimer(hwnd_, kReapplyTimer, 2000, nullptr);
    return;
  }
  if (styler_->IsActive()) return;  // the DLL is still there, so Explorer did not actually restart
  OnExplorerRestarted();
}

void App::OnExplorerRestarted() {
  if (safe_ || !shellApplied_) return;
  // Explorer restarted, and our DLL went with it.
  shellApplied_ = false;
  UpdateFullscreenBar();
  if (RecordExplorerRestart()) {
    settings_.safeMode = true;
    settings_.Save();
    SetSafeMode(true, SafeReason::CrashGuard);
    Notify(L"Vitrail switched to safe mode",
           L"Explorer restarted twice within 5 minutes while restyled. The taskbar is left as it is. Untick "
           L"Safe mode in the tray menu to try again.");
    return;
  }
  Log(L"Explorer restarted. Reapplying the taskbar styling in 2 seconds.");
  SetTimer(hwnd_, kReapplyTimer, 2000, nullptr);
}

void App::KillSwitch() {
  // The kill switch must work even when something is wrong: short timeouts, and if the DLL in
  // Explorer does not answer, restart Explorer, which always brings back the stock taskbar.
  Log(L"Kill switch: restoring the shell and exiting.");
  KillTimer(hwnd_, kReapplyTimer);
  if (styler_ && !styler_->Unload(1500) && styler_->IsActive()) {
    Log(L"Kill switch: the styling DLL did not answer. Restarting Explorer.");
    RestartExplorer();
  }
  if (flyouts_) flyouts_->Unload(1500);
  CloseSettingsWindow();
  if (hwnd_) DestroyWindow(hwnd_);
}

void App::Quit() {
  KillTimer(hwnd_, kReapplyTimer);
  if (styler_ && !styler_->Restore(5000)) {
    Log(L"Quit: the styling DLL did not confirm the restore. It will restore itself when Vitrail exits.");
  }
  if (flyouts_ && !flyouts_->Restore(3000)) {
    Log(L"Quit: Start or Quick Settings did not confirm the restore. They restore themselves when Vitrail exits.");
  }
  CloseSettingsWindow();
  if (hwnd_) DestroyWindow(hwnd_);
}

}  // namespace

int RunApp(HINSTANCE instance) {
  const LaunchOptions opts = ParseCommandLine();

  if (opts.injectFor != 0) return RunInjectHelper(opts.injectFor);
  if (opts.settingsWindow) return RunSettingsWindow(instance);

  if (opts.quit || opts.kill || opts.shellOn || opts.shellOff || opts.dumpTree || opts.restartExplorer) {
    if (HWND running = FindWindowW(kMainWindowClass, nullptr)) {
      RemoteCommand cmd = RemoteCommand::Quit;
      if (opts.kill) cmd = RemoteCommand::KillSwitch;
      else if (opts.shellOn) cmd = RemoteCommand::ShellOn;
      else if (opts.shellOff) cmd = RemoteCommand::ShellOff;
      else if (opts.dumpTree) cmd = RemoteCommand::DumpTree;
      else if (opts.restartExplorer) cmd = RemoteCommand::RestartExplorer;
      PostMessageW(running, WM_VITRAIL_COMMAND, static_cast<WPARAM>(cmd), 0);
    }
    return 0;
  }

  // If Vitrail was started from inside a packaged (MSIX) app, it inherits that app's package context:
  // its writes under %LOCALAPPDATA% are redirected to a private folder that explorer.exe cannot see,
  // so the taskbar DLL could not be loaded. Start a clean copy through the shell instead.
  UINT32 packageNameLength = 0;
  if (GetCurrentPackageFullName(&packageNameLength, nullptr) != APPMODEL_ERROR_NO_PACKAGE) {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const std::wstring args = std::wstring(L"\"") + exe + L"\"";
    Log(L"Started inside another app's package context. Relaunching through Explorer.");
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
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
