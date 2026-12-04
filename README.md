# Vitrail

A personal Windows 11 app that gives the shell a glass look and adds taskbar widgets.
Native C++ (Win32, Direct2D). No admin rights, no telemetry: all data stays in `%LOCALAPPDATA%\Vitrail`.

Design notes and the chosen approach (hybrid: XAML styling inside the shell, widgets in Vitrail's own
windows) are in [docs/01-research-and-options.md](docs/01-research-and-options.md).
Memory and CPU results per milestone are in [docs/measurements.md](docs/measurements.md).

## Status

| Milestone | Content | State |
|---|---|---|
| 0 | Tray icon, settings, kill switch, safe mode, measurement and test scripts | done |
| 1 | Glass pills on the taskbar | next |
| 2 | System monitor pill | |
| 3 | Media widget and volume mixer | |
| 4 | Clipboard history and notepad | |
| 5 | Start menu and flyout glass | |

## Build

Needs Visual Studio 2022 Build Tools with "Desktop development with C++" and a Windows 11 SDK.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

The app is `build\Release\Vitrail.exe`.

## Safety

- **Kill switch:** Ctrl+Alt+Shift+F12 (or `Vitrail.exe --kill`, or the tray menu) restores the shell
  and quits. The hotkey can be changed in `settings.ini` (`[KillSwitch] Modifiers`, `VirtualKey`).
- **Safe mode** makes no shell changes. Start it with `Vitrail.exe --safe`, hold Shift while Vitrail
  starts, or tick "Safe mode" in the tray menu (remembered).
- `Vitrail.exe --quit` quits the running copy normally.

## Tests and measurements

```powershell
.\tools\test-m0.ps1
```

```powershell
.\tools\measure.ps1 -Baseline
```

```powershell
.\tools\measure.ps1 -Label "M0 idle" -Append
```

Take the baseline while Vitrail is not running, then measure while it runs.
