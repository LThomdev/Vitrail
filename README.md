# Vitrail

A personal Windows 11 app that gives the shell a glass look and adds taskbar widgets.
Native C++ (Win32, C++/WinRT). No admin rights, no telemetry: all data stays in `%LOCALAPPDATA%\Vitrail`.

Design notes and the chosen approach (hybrid: XAML styling inside the shell, widgets in Vitrail's own
windows) are in [docs/01-research-and-options.md](docs/01-research-and-options.md).
Memory and CPU results per milestone are in [docs/measurements.md](docs/measurements.md).

## Status

| Milestone | Content | State |
|---|---|---|
| 0 | Tray icon, settings, kill switch, safe mode, measurement and test scripts | done |
| 1 | Glass pills on the taskbar | done |
| 2 | System monitor pill | next |
| 3 | Media widget and volume mixer | |
| 4 | Clipboard history and notepad | |
| 5 | Start menu and flyout glass | |

## Build

Needs Visual Studio 2022 Build Tools with "Desktop development with C++" and the Windows 11 SDK
(10.0.26100 or later, which includes C++/WinRT).

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
```

```powershell
cmake --build build --config Release
```

This builds `build\Release\Vitrail.exe` and `build\Release\VitrailTap.dll` (keep them together).

## How the taskbar glass works

The Windows 11 taskbar is XAML running inside explorer.exe. Vitrail uses XAML Diagnostics, the
documented API that Visual Studio's Live Visual Tree uses: a short-lived helper (`Vitrail.exe --inject`)
calls `InitializeXamlDiagnosticsEx`, and Windows loads `VitrailTap.dll` into Explorer. The DLL hides the
taskbar's background rectangles (opacity 0, originals kept) and adds its own pill shapes behind the
buttons. It changes nothing else, and it puts everything back on quit, on safe mode, and by itself if
Vitrail dies.

Glass settings live in `%LOCALAPPDATA%\Vitrail\settings.ini` under `[Glass]` (tray menu → Glass
settings…) and apply as soon as the file is saved: `Blur` (acrylic, gaussian, none), `BlurAmount`,
`Tint`, `RimLight`, `CornerRadius`, `Inset`, `Padding`, `GroupGap`.

Things worth knowing:

- **One injection per Explorer.** XAML Diagnostics in Explorer doesn't reliably accept a second
  connection after an earlier one was closed. On build 26300 that made Explorer crash inside
  Windows.UI.Xaml.dll. So after a quit, the DLL stays in Explorer, dormant: the taskbar is fully
  restored, it does no work, and its memory is too small to measure. The next Vitrail start reattaches
  to it. The kill switch is the exception. It unloads the DLL completely, and after that Vitrail won't
  restyle that Explorer until Explorer restarts (tray menu → Restart Explorer).
- **Smart App Control** blocks Explorer from loading the unsigned `VitrailTap.dll`. Turn it off, or sign
  the DLL with a certificate it trusts.
- **App package context.** A process started from inside an MSIX app (for example a terminal
  inside the Claude desktop app) has its `%LOCALAPPDATA%` writes redirected, and Explorer can't see
  them. Vitrail detects this and relaunches itself through explorer.exe. Command-line switches such as
  `--safe` are lost in that relaunch, so hold Shift instead.

## Safety

- **Kill switch:** Ctrl+Alt+Shift+F12 (or `Vitrail.exe --kill`, or the tray menu) restores the shell,
  unloads the DLL from Explorer, and quits. If the DLL doesn't answer within 1.5 s, it restarts Explorer.
  The hotkey can be changed in `settings.ini` (`[KillSwitch] Modifiers`, `VirtualKey`).
- **Safe mode** makes no shell changes. Start it with `Vitrail.exe --safe`, hold Shift while Vitrail
  starts, or tick "Safe mode" in the tray menu (remembered).
- **Crash guard:** if Explorer restarts twice within 5 minutes while restyled, Vitrail switches to safe
  mode and stays there until you untick it (or run `Vitrail.exe --shell-on`).
- **Explorer restarts** (crash or Task Manager) are detected through TaskbarCreated, and the glass is
  reapplied after 2 seconds.
- Other commands for the running copy: `--quit`, `--shell-off`, `--shell-on`, `--restart-explorer`,
  `--dump-tree` (writes the taskbar's visual tree to `tap-tree.txt`).

## Tests and measurements

```powershell
.\tools\test-m0.ps1
```

```powershell
.\tools\test-m1.ps1
```

test-m1 uses the real taskbar and restarts Explorer up to 4 times. It leaves Vitrail stopped and
`settings.ini` as it was.

```powershell
.\tools\measure.ps1 -Baseline
```

```powershell
.\tools\measure.ps1 -Label "M1 idle" -Append
```

Take the baseline while Vitrail is not running (ideally on a freshly restarted Explorer), then measure
while it runs.
