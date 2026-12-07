#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>
#include <string_view>

namespace vitrail {

inline constexpr wchar_t kAppName[] = L"Vitrail";
inline constexpr wchar_t kAppVersion[] = L"0.1.0";
inline constexpr wchar_t kMainWindowClass[] = L"Vitrail.Host";
inline constexpr wchar_t kInstanceMutex[] = L"Local\\Vitrail.SingleInstance";
// The settings window (Vitrail.exe --settings), its own process while it is open.
inline constexpr wchar_t kSettingsWindowClass[] = L"Vitrail.Settings";

// Private messages handled by the host window.
inline constexpr UINT WM_VITRAIL_TRAY = WM_APP + 1;     // tray icon callback
inline constexpr UINT WM_VITRAIL_COMMAND = WM_APP + 2;  // wParam = RemoteCommand, sent by a second instance
// Sent by VitrailTap.dll whenever it changes: wParam = right edge of the Widgets button's pill, in
// physical pixels from the taskbar window's left edge (0 = no Widgets button on the left).
inline constexpr UINT WM_VITRAIL_WIDGETS_EDGE = WM_APP + 10;

// What comes up over a full-screen app when the pointer is on the bottom edge of the screen: nothing, only
// the app buttons with Start, or the whole taskbar with Vitrail's pills.
enum class BarOverFullscreen : int { Off = 0, Apps = 1, Whole = 2 };

enum class RemoteCommand : WPARAM {
  AlreadyRunning = 1,  // a second copy was started: tell the user
  Quit = 2,            // normal quit (Vitrail.exe --quit)
  KillSwitch = 3,      // same as the kill switch hotkey (Vitrail.exe --kill)
  ShellOff = 4,        // safe mode for this session: restore the shell (Vitrail.exe --shell-off)
  ShellOn = 5,         // leave session safe mode and restyle the shell (Vitrail.exe --shell-on)
  DumpTree = 6,        // write the taskbar's visual tree to tap-tree.txt (Vitrail.exe --dump-tree)
  RestartExplorer = 7, // restart Explorer and restyle it (Vitrail.exe --restart-explorer)
  SettingsChanged = 8, // the settings window saved settings.ini: apply now, without waiting
  ClearClipboard = 9,  // the settings window: delete the whole clipboard history
};

}  // namespace vitrail
