#pragma once

// Messages and identifiers shared by Vitrail.exe (the host) and VitrailTap.dll, the small DLL that
// Windows loads into explorer.exe through XAML Diagnostics to restyle the taskbar.

#include "common.h"

namespace vitrail {

// {6A1C3E52-8F0B-4C77-9D3E-5B2A7F1C4D90}
inline constexpr CLSID CLSID_VitrailTap = {0x6a1c3e52, 0x8f0b, 0x4c77, {0x9d, 0x3e, 0x5b, 0x2a, 0x7f, 0x1c, 0x4d, 0x90}};

// The DLL creates a message-only window of this class on explorer's XAML thread.
// The host finds it with FindWindowEx(HWND_MESSAGE, ...).
inline constexpr wchar_t kTapWindowClass[] = L"Vitrail.Tap";

// Set by the DLL when XAML refuses its visual tree subscription on this connection, so the inject
// helper can retry right away on the next endpoint name.
inline constexpr wchar_t kTapAdviseFailedEvent[] = L"Local\\Vitrail.TapAdviseFailed";

// XAML Diagnostics in Explorer does not reliably accept a second connection after an earlier one was
// closed (AdviseVisualTreeChange fails with E_UNEXPECTED, or Explorer fails fast inside
// Windows.UI.Xaml.dll). So the DLL is injected at most once per explorer.exe process: on quit it
// restores the taskbar and goes dormant, and the next Vitrail reattaches to it with WM_TAP_ATTACH.
// It creates this named event (with %lu = explorer's pid) and never closes it, so the host can tell
// that this Explorer has been used even after the kill switch unloaded the DLL.
inline constexpr wchar_t kTapUsedEventFormat[] = L"Local\\Vitrail.TapUsed.%lu";

inline constexpr UINT WM_TAP_RELOAD = WM_APP + 20;  // re-read settings.ini and restyle
inline constexpr UINT WM_TAP_UNLOAD = WM_APP + 21;  // restore the taskbar and unload the DLL (kill switch)
inline constexpr UINT WM_TAP_DUMP = WM_APP + 22;    // write the taskbar's visual tree to tap-tree.txt
inline constexpr UINT WM_TAP_ATTACH = WM_APP + 23;  // wParam = host pid: follow this host and apply the style
inline constexpr UINT WM_TAP_DETACH = WM_APP + 24;  // restore the taskbar and go dormant (quit, safe mode)

// Where one of Vitrail's own pills is, so the taskbar leaves its clicks alone. wParam = left | right << 16
// | index << 32 (index below kBarHoles), lParam = top | bottom << 16, in pixels from the taskbar window's
// top left corner. All 0: that pill is hidden.
inline constexpr UINT WM_TAP_HOLE = WM_APP + 25;
inline constexpr size_t kBarHoles = 3;

// wParam = BarOverFullscreen: bring the taskbar in front of a full-screen app, or (Off) put it back.
inline constexpr UINT WM_TAP_RAISE = WM_APP + 26;

// VitrailShell.dll puts the glass on the Start menu (StartMenuExperienceHost.exe) and Quick Settings
// (ShellHost.exe). XAML Diagnostics refuses those processes, so the host loads it with a short-lived
// WH_GETMESSAGE hook (export "ShellHook"); the DLL then keeps itself loaded. It creates a message-only
// window of this class on each XAML thread, and takes the same WM_TAP_RELOAD / ATTACH / DETACH /
// UNLOAD messages as the taskbar DLL. Until the first WM_TAP_ATTACH it changes nothing.
inline constexpr wchar_t kShellWindowClass[] = L"Vitrail.Shell";
inline constexpr char kShellHookExport[] = "ShellHook";

// Initialization data passed through InitializeXamlDiagnosticsEx: "host=<pid>".
// The DLL watches that process and restores the taskbar by itself if the host dies.

}  // namespace vitrail
