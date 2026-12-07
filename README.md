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
| 2 | System monitor pill | done |
| 3 | Media widget and volume mixer | done |
| 5 | Start menu and Quick Settings glass (done before 4) | done |
| 4a | Clipboard history | done |
| 4b | Notepad | next |

## Build

Needs Visual Studio 2022 Build Tools with "Desktop development with C++" and the Windows 11 SDK
(10.0.26100 or later, which includes C++/WinRT).

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
```

```powershell
cmake --build build --config Release
```

This builds `build\Release\Vitrail.exe`, which works on its own. It carries `VitrailTap.dll` and
`VitrailShell.dll` inside it and writes them to `%LOCALAPPDATA%\Vitrail\tap` when it needs them.

## How the taskbar glass works

The Windows 11 taskbar is XAML running inside explorer.exe. Vitrail uses XAML Diagnostics, the
documented API that Visual Studio's Live Visual Tree uses: a short-lived helper (`Vitrail.exe --inject`)
calls `InitializeXamlDiagnosticsEx`, and Windows loads `VitrailTap.dll` into Explorer. The DLL hides the
taskbar's background rectangles (opacity 0, originals kept) and adds its own pill shapes behind the
buttons. It also cuts holes in the taskbar's window where Vitrail's own pills are, so that they get their
clicks even while the taskbar has the focus, and brings the taskbar up over full-screen apps (see
[below](#full-screen-apps)). It puts everything back on quit, on safe mode, and by itself if Vitrail dies.

Glass settings live in `%LOCALAPPDATA%\Vitrail\settings.ini` under `[Glass]`. Change them in the
settings window (see [Settings window](#settings-window)) or edit the file (tray menu → Edit
settings.ini). Either way they apply as soon as the file is saved:

| Key | Values |
|---|---|
| `Blur` | `acrylic`, `gaussian`, `none` |
| `BlurAmount` | extra blur for `gaussian` |
| `TintSource` | `custom`, or `accent` to take the colour from Windows' accent colour (the tint's transparency is kept) |
| `Tint` | `#AARRGGBB`, the tint over the blur (in light mode too, unless `LightTint=1`) |
| `LightTint`, `TintLight` | `1` and a colour: a different tint while Windows is in light mode |
| `RimLight`, `RimColor` | strength (0–100) and colour of the light along the top edge |
| `OutlineWidth`, `OutlineColor` | an outline round each pill, 0–4 px (0 = none) |
| `PillApps`, `PillWidgets`, `PillTray`, `PillMonitor`, `PillMedia` | `1` = that part is a pill (fully rounded ends), `0` = corners of `CornerRadius`. Apps = the app buttons with Start, Widgets = the weather button, Tray = tray and clock, Monitor and Media = Vitrail's own pills (the clipboard button follows Monitor) |
| `CornerRadius` | 0–32 px, for the parts that aren't pills and for the panels |
| `Inset`, `Padding`, `GroupGap` | gap above and below, space around the icons, gap that splits groups |
| `Magnify`, `RoundHighlights`, `HoverHighlight`, `ActiveHighlight`, `HoverIndicator`, `HoverGlow` | the app button effects below |
| `FullscreenBar` | what the bottom edge of the screen brings up over a full-screen app: `apps` (default), `all` or `off` (see [below](#full-screen-apps)) |
| `StartGlass`, `QuickSettingsGlass` | `1` = the same glass on the Start menu and on Quick Settings (see [below](#start-and-quick-settings-glass)), `0` = Windows' own look |

Settings files from before the pill keys keep their look: `CornerRadius=-1` (round) becomes all
pills with a 12 px radius for the panels, and a fixed radius turns every pill key off. Presets saved
before then load the same way.

`TintSource=accent` and `LightTint=1` follow Windows: the glass updates by itself when you switch
light/dark mode or change the accent colour.

The app buttons get three changes of their own, also put back on quit and in safe mode:

- **Dock magnify** (`Magnify=100`, in percent, 0–150, 0 = off): like the macOS Dock. The icon under
  the pointer grows from the bottom up and pops out above the bar (100 = twice its size). The icons
  next to it grow too, less with distance: about 60% as much for the next one, 14% for the one after.
  The icons slide apart so they never overlap. The pill widens with them, and each app's highlight
  and running dot move with its icon. Everything eases in and out and follows the pointer smoothly.
  The taskbar's window is only as tall as the bar, so the enlarged icons are drawn in a click-through
  overlay just above it: clicks and hovers still go to the taskbar underneath. The part of an icon
  that pops out above the bar counts as the icon: resting the pointer there keeps it magnified (and
  keeps an auto-hiding taskbar up), and clicking it (left, right or middle) does what clicking the
  button does. Windows covers that spot with an invisible window of its own whenever a window preview
  is open, so Vitrail catches those clicks with a mouse hook that exists only while the pointer is on
  the enlarged tops, and replays them on the button below. While the overlay is
  showing, the real icons are hidden, and the copies use the full-size icon from the shell (the
  taskbar's own are 24 px, which would look blurry at twice the size). Start and Task view mirror their
  animated icons live. Magnify only runs while the pointer is over the icons. It stops when the pointer
  leaves the taskbar, even if it jumps away, and when the taskbar auto-hides. When the pointer
  leaves, the icons shrink back in about a fifth of a second, before an auto-hiding taskbar starts
  to slide away, so they go down with it. The shrink is played by the compositor, so it finishes on
  time even when Explorer holds up the taskbar for a moment (it often does when an app's tooltip was
  showing). Not shown in the overlay:
  badges on icons (unread counts). An app with no full-size icon (RemNote here) uses its 24 px one.
  When an app that isn't pinned closes, Explorer keeps its button, parked off-screen, to reuse for
  the next app that opens. Parked buttons get no copy, and a reused one picks up its new app's icon.
- **Round highlights** (`RoundHighlights=1`): the highlight behind the active app (and Start,
  Search, Task view) is a circle that fits inside the pill, instead of Windows' rounded square.
- **No hover highlight** (`HoverHighlight=0`): pointing at an app no longer lights up a square behind
  it. The magnified icon shows where the pointer is. The active app keeps its highlight, and pressing a button
  still shows it.
- **No active app highlight** (`ActiveHighlight=0`): the app whose window is in front loses the square
  behind it. Its running indicator (the blue bar) still shows which one it is, and a press still flashes.

- **Hover indicator** (`HoverIndicator=1`, the default; needs `Magnify` above 0): the running
  indicator under the icon you point at grows into a short bar at full brightness in its own colour.
  An app that isn't open gets a faint dot. The bar always belongs to the button the pointer is in and
  glides over when that changes.
- **Hover glow** (`HoverGlow=1`, off by default; needs `Magnify`): a soft round light, in the light
  edge colour (`RimColor`), behind the magnified icon under the pointer.

While icons magnify, each app's highlight and running indicator slide along with its icon. Explorer
clips every button to its own slot, so Vitrail widens that clip sideways while magnifying and puts it
back afterwards; otherwise the indicators were cut off partway.

Windows' own blur is the weakest blur you can get. Windows hands Vitrail the background already
blurred, so `Blur=gaussian` adds `BlurAmount` of extra blur on top of it, and the difference is
subtle. No setting makes the glass clearer than acrylic except `Blur=none`.

The taskbar pills blur with the taskbar's own acrylic brush, with its tint turned off and Vitrail's
tint laid on top. That is the only kind of blur Windows allows inside Explorer's taskbar: a new
acrylic brush shows only its flat fallback colour there, and a Composition backdrop draws black. So the
extra Gaussian blur applies to Vitrail's own pills and panels (monitor, media). On the taskbar,
`Blur=gaussian` looks the same as `acrylic`.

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
  built into a packaged app) has its `%LOCALAPPDATA%` writes redirected, and Explorer can't see
  them. Vitrail detects this and relaunches itself through explorer.exe. Command-line switches such as
  `--safe` are lost in that relaunch, so hold Shift instead.

## Full-screen apps

Move the pointer to the bottom edge of the screen while an app is full screen, and the app icons (with
Start) slide up over it, with the glass, the magnify and the window previews. The app keeps the focus until
you click an icon. The icons go again when the pointer leaves them.

- `FullscreenBar=all` brings up the whole taskbar with Vitrail's pills, and `off` leaves full-screen apps
  alone. It is also in the settings window, under Full-screen apps.
- It works with and without Windows' auto-hide. A taskbar that doesn't auto-hide appears at once instead of
  sliding in.
- It waits a tenth of a second, so brushing the edge does nothing. It also does nothing while a mouse
  button is down or the app hides the pointer, as games that steer with the mouse do.
- It needs the taskbar DLL, so not in safe mode, and it works on the display with the main taskbar.
- Not tested with games. One that takes over the display (exclusive full screen) may not show anything over
  it; borderless or windowed full screen is like any other app.
- Nothing polls: an invisible window, one pixel high, lies along the bottom edge while an app is full
  screen. The bottom row of pixels therefore doesn't reach the app.

## Settings window

Tray menu → Settings… (or starting `Vitrail.exe` again while it runs) opens a window
with Windows' own controls, in light or dark to match Windows. Every change applies to the taskbar at
once, and a preview at the top shows the glass over a colourful background.

- **Presets:** built-ins (Vitrail default, Clear, Frosted, Smoke, Accent glow, Outlined, Solid) and
  your own. "Save" stores the current look under a name in `%LOCALAPPDATA%\Vitrail\presets.ini`; your
  presets show with "(yours)" and can be deleted. A preset sets the glass, colours and shape only:
  magnify, the highlights and the monitor stay as they are.
- **Glass, Colour, Shape, Taskbar icons, System monitor, Media, Clipboard history:** every key in the
  table above, plus the monitor's `Enabled`, `Position` and `Folded`, `[Media] Enabled`, and the
  `[Clipboard]` keys except the hotkey. Colours open a picker with a spectrum, transparency and a hex box.
- **Startup:** Start with Windows and Start in tray, both on by default (`[General] StartWithWindows`,
  `StartInTray`). Start with Windows adds a `Vitrail` value to
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` that points at the running `Vitrail.exe`;
  turning it off deletes that value and nothing else. With Start in tray off, the settings window
  opens each time Vitrail starts.
- **Undo changes** puts back every setting as it was when the window opened. **Reset to defaults**
  goes back to Vitrail's defaults (Undo still brings yours back). **Edit settings.ini** opens the file.
- Only the keys you change are written; comments and other keys in `settings.ini` are kept.
- The window is a separate process (`Vitrail.exe --settings`) that exits when you close it, so it costs
  nothing while closed. While open it uses about 38 MB. The 80 MB budget applies to Vitrail running in the tray, not
  while this window is open (see [docs/measurements.md](docs/measurements.md)).

## System monitor

A small glass pill sits on the taskbar, in the free space between the app buttons and the tray. It
shows CPU, memory, GPU and disk activity, and download and upload speed, updated once a second. Click
it to open a panel with 60-second charts of each, and the processes using the most memory. Hover a
chart to read all five values at that moment. Esc, a click elsewhere, or a second click on the pill
closes the panel.

- **Right-click** the pill to open Task Manager. Windows runs Task Manager elevated on an
  administrator account, so it may not respond to tools that send it input.
- **Fold:** the arrow at the pill's left end folds it down to CPU and memory (‹) and back (›). It is
  remembered as `[Monitor] Folded`, also in the settings window. The clipboard button stays beside it.
  Where both don't fit, the unfolded pill first gets narrower (short rates such as `1.2M`), then leaves
  out the network speeds. They are still in the panel.
- The pill is one of Vitrail's own windows, placed over the taskbar. It doesn't change the taskbar,
  so it also runs in safe mode. It hides when the taskbar auto-hides, when a full-screen app is in
  front (unless `FullscreenBar=all` brought the taskbar up), or when there is no room.
- Settings are in `settings.ini` under `[Monitor]`: `Enabled` (1 or 0), `Position` (`auto`,
  `right` = left of the tray, `left` = left of the app buttons; `auto` tries right first) and
  `Folded` (1 or 0). The pill uses the `[Glass]` settings too.
- **Battery saver and transparency effects.** While battery saver is on, or transparency effects are
  off in Windows' settings, Windows gives no blurred backdrop to normal windows (it comes out black)
  and the taskbar's own glass turns into a plain dark or light colour. Vitrail's pills and panels then
  use the same plain colour under the tint, so everything still matches. The blur comes back by itself
  about a second after battery saver turns off.
- **Motion.** Panels grow out of their pill and fade when they close, and the pills slide and fade.
  Windows' compositor runs the animations without extra images or redraws. With Windows' "Animation
  effects" setting off, everything opens and closes at once.
- How the values are read, with no admin rights and no performance counters:
  - CPU: `GetSystemTimes`. This matches Task Manager's "% Processor Time" in Performance Monitor,
    not its "Utility" number, which also counts turbo frequency and can read higher.
  - Memory: `GlobalMemoryStatusEx`.
  - GPU: the busiest engine of the busiest GPU, from the kernel display driver's running-time
    statistics (`D3DKMTQueryStatistics`). This is how Task Manager picks its GPU number.
  - Network: all physical adapters that are up (`GetIfEntry2`; the list of adapters is read again when
    Windows reports a change, and once a minute).
  - Disk: active time of the busiest physical disk (`IOCTL_DISK_PERFORMANCE`).
- The process list is only read while the panel is open, once a second, on a worker thread. Processes
  with the same name are added up (for example all `chrome.exe`). Memory is the private working set,
  the same figure as Task Manager's "Memory" column.

## Media widget

When an app plays media and tells Windows about it (Spotify, browsers, the Media Player app and most
others do), a glass pill appears on the taskbar with the cover, the title and artist, and previous,
play/pause and next buttons. On a centred taskbar it sits in the free space just right of the
Widgets (weather) button; with the app buttons on the left it sits left of the monitor pill. It
disappears when no app has a media session left. A paused app keeps its pill. The pill has the same
width for every song, so its buttons stay in the same place; a long title is cut off.

Click the pill (not its buttons) to open the panel:

- A bigger cover, the app's name, the title and artist.
- A seek bar with the time played and the length. Click or drag it to jump, if the app allows seeking.
- Previous, play/pause and next.
- When more than one app has a session, a row of buttons to switch between them. The pill follows
  the session Windows treats as current (the one the media keys control). A session you pick stays
  shown until Windows changes its current session, for example when another app starts playing.
- **Volume:** the master volume of the default output device, and one row per app that has audio
  open, up to 8 in the order Windows lists them (a line below says how many more are in Windows'
  volume mixer). Click or drag a slider, or use the mouse wheel
  (2% a notch). Click the icon to mute or unmute. These are the same settings as Windows' volume
  mixer, so changes show there too and are kept by Windows, not by Vitrail.
- Esc, a click elsewhere, or a second click on the pill closes the panel.

Details:

- Media comes from Windows' media session API (`GlobalSystemMediaTransportControlsSessionManager`).
  Vitrail reacts to its events; there is no polling. Covers are decoded once per track and scaled down
  to 192 px.
- The volume rows come from Core Audio (`IAudioSessionManager2`). They are read only while the panel
  is open, once a second, so a closed panel costs nothing.
- `settings.ini` has one key for it, `[Media] Enabled` (1 or 0), also in the settings window. The
  pill and panel use the `[Glass]` settings, and the pill hides with the taskbar, behind full-screen
  apps, and when there is no room, like the monitor pill.
- The Widgets button's position comes from the taskbar styling DLL. In safe mode (no DLL) Vitrail
  assumes the button is about 160 px wide.
- `tools/media-test.html` plays three minutes of silence with a title, artist and cover, for testing
  without sound. Open it with `#second` for a second session.

## Clipboard history

Vitrail keeps the text and images you copy. Press **Win+Alt+V**, or click the clipboard button left of
the monitor pill, to open the list: pinned items first, then recent ones, newest first.

- **Click an item** (or pick it with the arrow keys and press Enter) to paste it into the window you were
  in. It also becomes the current clipboard content. With `PasteOnClick=0` it is only copied.
- **Type** to search. Search covers the first 1,024 characters of each text, not images.
- **Pin** (the pin, or Ctrl+P) keeps an item until you remove it, up to 200 of them. **Remove** is the
  bin, or Del. **Clear** deletes everything that isn't pinned; it asks first.
- Esc clears the search, then closes the panel. A click elsewhere closes it too.

What is kept:

- Plain text up to about a million characters, and images up to 40 megapixels. Formatting (bold, links,
  tables) isn't kept. Copied files aren't recorded. Copying the same thing again moves it to the top.
- The last 200 unpinned items, for 30 days, and at most 200 MB of unpinned images. Older ones are
  deleted at the next copy or when the panel opens.
- **Not passwords from apps that mark them.** Anything marked with Windows' documented formats
  (`ExcludeClipboardContentFromMonitorProcessing`, `CanIncludeInClipboardHistory` = 0) or the older
  `Clipboard Viewer Ignore` is skipped. A password copied from an app that doesn't mark it is recorded
  like any other text.

How it works:

- Windows reports clipboard changes (`AddClipboardFormatListener`); nothing polls. Each copy is read on
  a short-lived thread, so an app that is slow to hand over its data can't freeze Vitrail.
- The history is in `%LOCALAPPDATA%\Vitrail\clipboard`, every file encrypted with AES-256-GCM. The key is
  protected by Windows for your account (DPAPI): another user or another PC can't read a copy of the
  folder, but programs running as you could. Nothing leaves the PC, and the log never contains content.
- In memory there is only a short record per item. Images stay on disk; thumbnails are loaded while the
  panel is open.
- If the stored history can't be read, the folder is renamed to `clipboard-unreadable-…` and Vitrail
  starts a new one.
- Windows running as administrator don't accept the automatic paste from a normal program. The item is
  on the clipboard, so press Ctrl+V there.
- Settings are in `settings.ini` under `[Clipboard]`: `Enabled`, `Pill` (the button), `Images`,
  `PasteOnClick`, `MaxItems` (10 to 500), `KeepDays` (0 = no limit), `HotkeyModifiers` and `HotkeyKey`.
  Turning it off keeps what is stored; the settings window has a button that deletes everything.

## Start and Quick Settings glass

The Start menu and Quick Settings (Win+A) get the same tint, rim light, outline and corner radius as
the taskbar. Each has an on/off switch in the settings window (`StartGlass`, `QuickSettingsGlass`).

How it works:

- Both are XAML, in their own processes (`StartMenuExperienceHost.exe` and `ShellHost.exe`). XAML
  Diagnostics, which styles the taskbar, refuses those processes. Instead Vitrail sets a
  `WH_GETMESSAGE` hook on their threads for a few seconds, which makes Windows load
  `VitrailShell.dll` into them. The DLL keeps itself loaded and the hook is removed. No admin rights
  are needed, and nothing is written outside Vitrail's own folder.
- On the XAML thread the DLL finds the panels Windows draws with acrylic: Start's main panel and the
  side panel (`#AcrylicBorder`), Quick Settings' tiles (`#ControlCenterRegion`) and its media controls
  (`#MediaTransportControlsRegion`). Only those named panels are changed.
- The blur stays Windows' own. In these processes only the acrylic brushes Windows created actually
  blur: a new acrylic brush shows its solid fallback colour (Start's window is never the active one),
  and a Composition backdrop brush draws black. So the DLL sets the tint of Windows' brush to zero
  and lays Vitrail's tint, rim light and outline over it. The extra Gaussian blur therefore doesn't
  apply here, and `Blur=none` makes the panels transparent without blur.
- It puts everything back exactly as it was on quit, in safe mode, when Vitrail dies, and when the
  glass is switched off. The kill switch also unloads the DLL. If one of the processes doesn't
  answer, Vitrail ends it, and Windows starts it again within a second or two as it was.
- If Start or Quick Settings restarts twice within 5 minutes with the glass on, Vitrail leaves that
  part alone until it restarts (Explorer restarts take Start with them; those don't count). When
  one of them restarts for any other reason, the glass goes on the new process after 3 seconds.
- The DLL adds about 1 MB to each process and uses no CPU when idle: it works only when the panel
  opens or the settings change. Its log is `shell.log`.
- Notifications and the calendar aren't styled. They run sandboxed, and loading the DLL there would
  need Vitrail's folder to be readable by sandboxed apps.

## Safety

- **Kill switch:** Ctrl+Alt+Shift+F12 (or `Vitrail.exe --kill`, or the tray menu) restores the shell,
  unloads the DLLs from Explorer, Start and Quick Settings, and quits. If the taskbar DLL doesn't answer
  within 1.5 s, it restarts Explorer; if Start or Quick Settings doesn't, it ends that process (Windows
  starts it again as it was).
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

```powershell
.\tools\test-m2.ps1
```

```powershell
.\tools\test-buttons.ps1
```

```powershell
powershell -STA -ExecutionPolicy Bypass -File tools\test-m4.ps1
```

```powershell
powershell -STA -ExecutionPolicy Bypass -File tools\test-fullscreen.ps1
```

test-m1 uses the real taskbar and restarts Explorer up to 4 times. test-m2 moves the mouse, clicks
the monitor pill, opens a full-screen window and restarts Explorer once, so leave the mouse alone
while it runs. test-buttons moves the mouse over the app icons and toggles the button settings. Both leave Vitrail stopped and `settings.ini` as it was.
test-m4 uses the clipboard, the keyboard and the mouse for about a minute. It moves your own history
aside and puts it, the clipboard and `settings.ini` back.
test-fullscreen covers the screen with a striped window, moves the mouse and switches auto-hide off and on
for about a minute and a half. It leaves Vitrail stopped.

```powershell
.\tools\measure.ps1 -Baseline
```

```powershell
.\tools\measure.ps1 -Label "M1 idle" -Append
```

Take the baseline while Vitrail is not running, then measure while it runs. Explorer loads a second
batch of components about 5 minutes after it starts and grows by about 100 MB, so wait at least
6 minutes after an Explorer restart before taking the baseline.
