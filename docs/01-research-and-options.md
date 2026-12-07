# Vitrail: research, options and stack proposal

Status: waiting for the owner to choose an approach. No app code has been written yet.

## 1. How the Windows 11 taskbar can be restyled

Since 22H2 the Windows 11 taskbar is a Windows.UI.Xaml (UWP XAML, hosted in a XAML island) tree that
runs inside `explorer.exe`. Its main elements, as documented by the community styling guide, are:

- `Taskbar.TaskbarFrame > Grid#RootGrid > Taskbar.TaskbarBackground > Grid > Rectangle#BackgroundFill` (background)
- `Rectangle#BackgroundStroke` (top border line)
- `Taskbar.TaskListButtonPanel`, `Taskbar.TaskListButton` (app buttons)
- `Taskbar.ExperienceToggleButton#LaunchListButton` (Start), `SearchUx.SearchUI.SearchButtonRootGrid`
- `SystemTray.SystemTrayFrame`, `SystemTray.NotifyIconView`, `SystemTray.ChevronIconView`, `SystemTray.OmniButton` (tray, clock, quick settings)

The Start menu lives in `StartMenuExperienceHost.exe`, and the Quick Settings / notification flyouts in
`ShellExperienceHost.exe` / `ShellHost.exe`. They are also XAML.

### TranslucentTB (GPL-3.0)

- Licence: GNU GPL v3 (LICENSE.md in the repo).
- On Windows 11 it uses **XAML Diagnostics**: the main app asks Windows to load a "TAP" DLL
  (`ExplorerTAP`) into explorer.exe through `InitializeXamlDiagnosticsEx`. Its error message "Failed to
  initialize XAML Diagnostics" confirms this API. Inside explorer, `visualtreewatcher.cpp` calls
  `IVisualTreeService3::AdviseVisualTreeChange`, waits for `Taskbar.TaskbarFrame` and the
  `BackgroundFill` / `BackgroundStroke` rectangles, and replaces their brushes (including its own
  `XamlBlurBrush` for adjustable blur).
- `ExplorerHooks` is a separate Detours-style DLL that hooks `SetWindowCompositionAttribute`. It is for
  the old Windows 10 style taskbar, and its changelog says it is avoided on the modern XAML taskbar.
- It needs no admin rights.

### Windhawk "Windows 11 Taskbar Styler" (GPL-3.0)

- The Windhawk app is GPL-3.0. The styler mod's source says it is published under GPL v3. (Mods with no
  stated licence in that repo default to MIT; this one states GPL.)
- It uses the same XAML Diagnostics technique. Its readme says its VisualTreeWatcher is based on
  TranslucentTB's ExplorerTAP code.
- It is a generic engine: selectors such as `Taskbar.TaskListButton > Rectangle#BackgroundStroke` plus
  setters such as `CornerRadius=8` or `Fill:=<WindhawkBlur BlurAmount="10" TintColor="#80FF00FF"/>`.
  The Start Menu Styler mod does the same inside StartMenuExperienceHost.
- Windhawk injects through its own engine. Many *other* taskbar mods also hook internal functions of
  `taskbar.dll` found through Microsoft debug symbols. Those symbol-based hooks are what broke with the
  November 2026 update (KB5132061, build 26300.9974). The styler itself was only reported as loading
  more slowly.
- The styling guide repo has no licence file.

### Licence conclusion

Both projects are GPL-3.0. Copying their code would make Vitrail a GPL-3.0 work. For personal use that
has no practical cost (the GPL only applies obligations when you distribute), but it must stay GPL if
you ever share it.

**Plan: write Vitrail's code from scratch** against Microsoft's documented APIs
(`InitializeXamlDiagnosticsEx`, `IXamlDiagnostics`, `IVisualTreeService3`, `IObjectWithSite`),
using the element names above as facts. No GPL code is copied, so the licence stays your choice.

## 2. Options

### Option A: Injection (restyle the real taskbar in place)

Vitrail asks Windows to load a small native DLL into explorer.exe via XAML Diagnostics. The DLL
changes XAML properties: transparent background, per-group rounded "pills" with blur, tint, rim light
and corner radius, and margins for a floating look.

Pros
- The real taskbar keeps everything: pinned apps, jump lists, drag and drop, tray icons, badges,
  progress bars, notifications, accessibility.
- It is the only way to reach goal 5 (Start menu and flyouts), which are XAML in other shell processes.
- No admin rights. Adds a few MB to explorer.exe (estimate 2 to 6 MB, to be measured).

Risks
- A bug in the DLL can crash explorer.exe. Windows restarts it in a few seconds, but the taskbar and
  desktop flash. Mitigations: defensive code, a crash counter that switches to safe mode after two
  explorer crashes in 5 minutes, and a kill switch hotkey.
- It conflicts with other XAML Diagnostics users (TranslucentTB, Windhawk styler, ExplorerBlurMica).
  Run only one at a time.
- Some antivirus or game anti-cheat tools may flag code loaded into explorer.
- "Floating" is visual only. The taskbar window still reserves its strip of screen; the pills are drawn
  inside it with gaps.

What breaks on Windows updates
- Renamed or restructured XAML elements (it has happened with tray and search changes). Effect: a style
  silently stops applying. It should not crash if the code checks every lookup.
- Microsoft could restrict XAML Diagnostics in shell processes. It has worked since 2019; there is no
  sign of that, but it is possible.
- Not affected: symbol and offset hooks, because Vitrail would not use any. That avoids the most
  fragile category, the one that broke in November 2026.

### Option B: Overlay (no code in explorer)

Hide the real taskbar (auto-hide or hide `Shell_TrayWnd`) and draw Vitrail's own taskbar windows with
DWM acrylic and Direct2D.

Pros
- Explorer is never touched, so Vitrail cannot crash the shell. Restoring is just showing the taskbar.
- Survives Windows updates better.

Cons
- Everything must be rebuilt: running and pinned apps, grouping, thumbnails, jump lists (mostly
  undocumented), drag and drop, badges, progress, Start button, clock.
- Tray icons are effectively impossible without hooking explorer. The notification area would be lost
  or broken.
- Goal 5 (Start menu and flyouts) cannot be done.
- Larger memory footprint in Vitrail's own process.

### Option C (recommended): Hybrid

- Injection via XAML Diagnostics **only for styling** (goals 1 and 5). No function hooks, no symbols.
  All changes are in-memory property changes. Vitrail records originals and restores them on quit;
  restarting explorer restores everything as a last resort.
- The widget pills (system monitor, media, clipboard, notepad: goals 2 to 4) are **Vitrail's own
  windows** placed over a reserved slot on the taskbar. Widget code never runs inside explorer, so a
  widget bug can't take the shell down.
- **Safe mode** (`vitrail.exe --safe`, or holding Shift at startup, or automatic after repeated explorer
  crashes) skips all shell changes. Widgets still run as floating glass windows.
- **Kill switch** global hotkey (proposed Ctrl+Alt+Shift+F12, handled in Vitrail's own process):
  removes all styling, unloads the DLL and exits.
- **Explorer restart:** Vitrail listens for the `TaskbarCreated` broadcast and reapplies.

## 3. Stack proposal

**Recommended: native C++20, Win32, Direct2D, DirectWrite, DirectComposition, C++/WinRT, WIL. Built
with CMake and MSVC.**

| | Native C++ (Win32 + Direct2D) | C# / .NET (WPF or WinUI 3) |
|---|---|---|
| Idle private working set, host process with widgets | about 10 to 20 MB (estimate) | WPF about 40 to 70 MB, WinUI 3 about 60 to 100 MB, before any widgets |
| DLL inside explorer.exe | Must be native anyway | Loading the CLR into explorer adds 20 MB or more and risks version clashes, so it would still need a C++ DLL |
| 80 MB budget | Leaves most of the budget for chart history and image previews | Runtime alone uses half or more of the budget |
| Idle CPU | Fully event-driven, one coalesced 1 Hz timer for the monitor | GC and the UI framework add background wakeups |
| Effort | More code for UI drawing | Faster UI building |
| NativeAOT C# | Possible for the host (about 15 to 25 MB), but no XAML UI framework, so you write raw Win32/D2D anyway in a second language |

The deciding factors are the 80 MB limit and the fact that the explorer-side DLL must be native in any
case. One language for both halves keeps it simpler.

WinRT APIs Vitrail would use from C++/WinRT: `GlobalSystemMediaTransportControlsSessionManager`
(media and cover art), the Windows clipboard listener via `AddClipboardFormatListener`, and Core
Audio `IAudioSessionManager2` (per-app volume). The system monitor uses PDH and
`GetSystemTimes` / `GlobalMemoryStatusEx` / `GetIfTable2`, and D3DKMT or PDH GPU counters. The
process list is only queried while its panel is open.

## 4. Things to know before building

- **Build tools are not installed on this PC.** There is no Visual Studio, Windows SDK, CMake or
  .NET SDK. For C++ you need "Visual Studio 2022 Build Tools" (or VS Community) with the "Desktop
  development with C++" workload and a Windows 11 SDK. The installer asks for admin once; Vitrail
  itself won't need it.
- **Glass on Vitrail's own widget windows:** DWM's built-in acrylic gives a fixed blur strength. Tint,
  rim light and corner radius are adjustable, but the blur amount slider would only fully apply to the
  taskbar and Start menu (styled in XAML), not to the widget windows, unless further testing shows a
  composition backdrop with adjustable blur works in a normal window. I'll test this in milestone 1 and
  report rather than fake it.
- **Budget accounting:** I'll count memory added to explorer.exe and the other shell processes inside
  the 80 MB limit, and report dwm.exe separately (its memory grows with any blurred surface on screen).
- **Measurement:** a `tools/measure.ps1` script will record private working set (PSAPI
  `PrivateWorkingSetSize`) for Vitrail's processes, and before/after deltas for explorer.exe and
  dwm.exe, and average CPU over a 60-second idle window. Results go in `docs/measurements.md` after
  every milestone.

## 4b. Findings during milestone 1 (build 26300)

- **Injection that works:** the helper calls `InitializeXamlDiagnosticsEx(L"VisualDiagConnectionN",
  explorerPid, nullptr, dllPath, CLSID, initData)` and stays alive until the DLL reports in. Other endpoint
  names fail with 0x80070490. A window hook on the taskbar thread never loaded the DLL into Explorer.
- **"Not found" while Explorer is starting:** before Explorer has loaded XAML, the call returns
  0x80070490. Retries in the same process keep failing even after XAML loads, but a new helper process
  succeeds. So the host retries with a new helper every 2 s, for up to 30 s.
- **Only one connection per Explorer process:** after a session was closed cleanly (Unadvise, DLL
  unloaded), a second connection sometimes made `AdviseVisualTreeChange` fail with E_UNEXPECTED, and
  once made Explorer fail fast inside Windows.UI.Xaml.dll (stowed exception 0x8000FFFF). The DLL now
  stays dormant after a quit and is reattached later; see the README.
- **Smart App Control** blocks Explorer from loading an unsigned DLL (CodeIntegrity events
  3033/3077/3118).
- **MSIX package context** redirects `%LOCALAPPDATA%` for processes started from inside a packaged app,
  so a DLL path written there is invisible to Explorer.
- **Ending Explorer with exit code 1** is treated as "Exit Explorer", and Windows does not restart the
  shell. Vitrail uses Task Manager's exit code, and starts explorer.exe itself if no shell appears
  within 10 s.
- **Adjustable blur (corrected in milestone 2):** a composition `GaussianBlurEffect` over
  `CreateHostBackdropBrush()` runs without errors, both in Explorer's XAML and in Vitrail's own
  windows. But the host backdrop that DWM hands over is **already blurred** at a fixed strength. In
  milestone 2 the monitor panel was captured over a striped test pattern: 8 px stripes were fully
  smeared in every mode, and over 64 px blocks `BlurAmount=1`, `BlurAmount=60` and acrylic looked
  almost the same. So `BlurAmount` only adds blur on top of Windows' blur, and the effect is subtle.
  No documented API gives a weaker blur than DWM's: `CreateBackdropBrush()` only sees Vitrail's own
  visuals, and screen capture would be heavy and show a capture border. The M1 claim that the pills
  "honour BlurAmount" was too strong; the settings file and README now say what it really does.

## 4c. Findings during milestone 2

- **CPU:** `GetSystemTimes` matches Performance Monitor's "% Processor Time". Task Manager shows
  "% Processor Utility", which scales with turbo frequency and reads higher on a busy CPU. Getting
  that needs performance counters, so Vitrail shows the classic figure.
- **GPU:** `D3DKMTQueryStatistics` (node running time, in 100 ns units) needs no admin rights. Over a
  1 s window it matched the "GPU Engine" performance counters. The busiest engine is the figure Task
  Manager shows.
- **Disk:** `IOCTL_DISK_PERFORMANCE` works on `\\.\PhysicalDriveN` opened with no access rights, so no
  admin is needed. Active time = 1 − idle time / elapsed time.
- **Own windows with composition:** a Win32 window with `WS_EX_NOREDIRECTIONBITMAP`, a
  `DesktopWindowTarget` and `DWMWA_USE_HOSTBACKDROPBRUSH` gets the same backdrop as the taskbar
  pills. The Direct3D, Direct2D and composition stack costs about 20 MB of private memory once per
  process.
- **Taskbar child windows:** after an Explorer restart, `Shell_TrayWnd` exists for a while before its
  `TrayNotifyWnd` and `Start` children do, so the tracker looks for them again until they appear.
- **Explorer's own growth:** about 5 minutes after it starts, Explorer loads about 55 more DLLs and
  its private memory goes from about 110 MB to about 212 MB, with or without Vitrail. Measurements
  of Explorer must take their baseline after that point.

## 4d. Findings for the Dock-style magnify (after milestone 2)

- **How the macOS Dock does it:** the magnification falls off smoothly with the distance from the
  pointer, close to a Gaussian (or cosine) curve over a few icons each side. Icons grow from their
  base, and their neighbours slide apart so nothing overlaps: the shift of each icon is the integral
  of the extra width of the icons between it and the pointer. The user setting goes from no
  magnification up to about twice the size. Vitrail uses scale = 1 + (M − 1) · e^(−d²/2) (d in buttons)
  and the matching erf for the shift, with exponential easing in and out.
- **Drawing above the taskbar:** the taskbar's XAML island is only as tall as the bar, so nothing in its
  tree can go above it (no clip to turn off). A XAML `Popup` with `ShouldConstrainToRootBounds(false)`
  becomes its own topmost window (`Xaml_WindowedPopupClass`), rendered by Explorer's compositor in
  step with the taskbar, and it can sit above the bar. It moves with the taskbar, including when it
  auto-hides.
- **The overlay can end up under the bar:** the popup window and `Shell_TrayWnd` are both topmost,
  and Explorer sometimes brings the taskbar back to the top of the topmost band (seen after closing
  apps; not reproduced on demand). The enlarged icons then draw under the glass, dimmed, with Start
  and Task view missing. Vitrail checks the order when a magnify starts and on its 120 ms pointer
  check, and puts the overlay back on top (`SetWindowPos(HWND_TOPMOST)`, logged once).
- **Click-through:** an `HTTRANSPARENT` hit test on the popup window does not let the pointer through
  to the taskbar. `WS_EX_TRANSPARENT | WS_EX_LAYERED` (with the layered alpha set to 255) does.
- **Full-size icons:** the taskbar's own icon bitmaps are 24 px. The button's automation ID carries the
  app's ID (`Appid: <AUMID>` or `{KnownFolder GUID}\path`), and `shell:AppsFolder\<AUMID>` through
  `IShellItemImageFactory` gives a 48 px icon in 6 to 70 ms each. Vitrail loads them on the UI thread,
  one per 40 ms tick, since the DLL may be unloaded at any time and must not leave threads behind.
- **Start and Task view** draw their icons with an `AnimatedVisualPlayer`. A `CompositionVisualSurface`
  of its child visual mirrors it live into the overlay, even while the real icon has opacity 0.
- **Composition `Translation` counts in layout queries:** `TransformToVisual` includes it. The pill
  grouping has to subtract the slide, or the gaps that open between spread-out icons split the pill.
- **Synthetic input:** `SetCursorPos` produces no XAML pointer events in the taskbar (relative
  `mouse_event` moves do), and a pointer that jumps away produces no exit. While magnifying, a 120 ms
  timer compares the cursor with the bar's rectangle as a safety net.
- **The part of an icon above the bar (pop-out hover and clicks):**
  - The taskbar's `PointerExited` carries the last position inside the bar, so where the pointer went
    has to come from the real cursor.
  - XAML hit-tests popups ahead of the island's own content. A hit-testable overlay over the bar takes
    every pointer event from the buttons. The overlay is made hit-testable (and its window
    non-transparent) only while the cursor is on an enlarged top; a 15 ms timer follows the cursor
    there, since the taskbar sees no input. A non-transparent overlay at other times would also cover
    the 2 px strip that reveals a hidden taskbar.
  - Explorer counts the pointer over its own popup windows as being on the taskbar, so an auto-hiding
    taskbar stays up while the pointer rests on a top, and hides normally once it leaves.
  - While a window preview is open, Explorer's preview host (`XamlExplorerHostIslandWindow`, a
    full-screen topmost window) takes the clicks in the gap between the bar and the preview, which is
    where the enlarged tops are. The overlay never sees them. So, only while the cursor is on a top,
    a `WH_MOUSE_LL` hook (set on the taskbar's thread, removed when the cursor leaves the tops)
    swallows the press and the release there and replays the click with `SendInput` on the button
    straight below, then puts the cursor back. The replay carries a marker in `dwExtraInfo` so the
    hook lets it through. Pressing on a top and releasing elsewhere does nothing, like a button.
  - When a window preview closes, XAML replays the last pointer move it saw, at that old position,
    though the cursor may be far away (the message position says where it really is). Vitrail used to
    re-measure the root's screen position from every move, and that replay made the cursor look like
    it was still on the bar, so the icons stayed magnified. Now the root's offset in the taskbar window
    is measured once, the window's corner gives the rest, and moves whose XAML and message positions
    disagree are ignored.
  - **Auto-hide slides the bar on the taskbar's own thread.** It starts about 400 ms after the pointer
    leaves (394 to 447 ms measured, the same with Vitrail quit). While it slides, no XAML frame, timer
    or property change of Vitrail's runs or reaches the screen, and the overlay window stays where it
    was. A collapse still running then left the enlarged copies frozen in place while the bar slid
    away under them, and they vanished only once it had gone. So a collapse has to be over well
    before the slide can start, with the real icons back in place to slide away with the bar.
  - **Explorer can also stop the taskbar's thread right after the pointer leaves.** With an app's
    tooltip showing (hover a pinned app for a second or two, then leave quickly upward), the thread
    often ran one more frame and one timer tick within about 20 ms and then nothing until the bar had
    slid away, 470 to 610 ms later (6 of 10 straight-up exits). A collapse driven frame by frame,
    however short, froze half-way. So the collapse is now a compositor animation started the moment
    the pointer is found to have left: the copies' scale and translation and the highlights' and
    running indicators' translations animate back over 220 ms (cubic Bezier 0.2, 0.6, 0.35, 1), and a
    storyboard swaps the copies for the real icons at the end (XAML owns `Opacity`; `Opacity`
    storyboards also run on the compositor). The compositor plays all of it whatever the taskbar's
    thread is doing. Frames still follow along for the pill, which lives in the taskbar window and so
    slides with the bar anyway. A pointer that comes back during the collapse stops the animations
    where they are and the magnify carries on from there.
  - The tooltip itself stays up for about a second after the bar has hidden, and moves down with it.
    Stock Windows does the same.
  - Testing note: after an Explorer restart the desktop (`Progman`) is the foreground window, and an
    auto-hide taskbar never hides while the desktop is in front. Bring another window to the front
    before testing auto-hide.
- **Running indicators cut off (fixed 2026-12-05):** Explorer gives each `TaskListButton`'s visual an
  `InsetClip(0,0,0,0)`, so the highlight and `#RunningIndicator`, translated with the spread, were
  clipped at the edge of the button's own 44 px slot. A neighbour pushed 29 px left kept only a 1 px
  sliver of its indicator. While magnifying, Vitrail sets the clip's left and right insets to
  −4 slots and puts Explorer's values back when the dock ends (only if Explorer still uses that
  clip). `--dump-tree` now prints these clips (`VisualClip=`) and XAML `Clip`s.
- **Indicators stopped sliding again after a while (same day):** about half an hour later, with the
  clips still widened, the dump showed the indicators at their home positions while the icon copies
  spread. Restarting Vitrail (which looks every part up again) fixed it, so the stored
  `#RunningIndicator` element was most likely no longer the one shown: either Explorer swapped it,
  or it wasn't there yet when the button was first seen. Not reproduced on demand (opening and
  closing apps didn't trigger it). Each magnify now looks up the highlight, icon and indicator again
  and logs "Explorer replaced …" when they changed, so the next occurrence confirms the cause.
  Confirmed the same day: dragging an icon to a new place makes Explorer replace its indicator.
- **Dragging icons to reorder (fixed 2026-12-05):** Explorer moves the real button during the drag,
  which the hidden-icon/enlarged-copy magnify can't follow. Icons overlapped mid-drag, and after the
  drop a stale copy sat over the wrong slot until the pointer left. The magnify now switches off as
  soon as a left press moves a little less than `SM_CXDRAG`, so Windows' own drag shows, and stays
  off until the button is up and 450 ms have passed. Separately, the pills split around the dropped
  button for about 0.5 s. Explorer animates a reorder FLIP-style: each moved button gets a Translation
  from its old place that slides to 0, and `TransformToVisual` includes it, so the pills were laid out
  for the old order. The pill grouping now uses each button's layout position (`ActualOffset`).
  The tap also does one more layout pass 400 ms after the last `LayoutUpdated`, for composition-only
  changes that raise no layout event.
- **Other everyday actions checked with Vitrail on (2026-12-05):** an app opening and closing (the
  pill grows and shrinks), a right-click jump list and Esc, window previews (moving into one collapses
  the magnify), and opening Start from the top of its enlarged icon all behaved. After Start is closed
  with Esc, the taskbar keeps keyboard focus and an auto-hide bar stays up until another window is
  activated. Stock Windows does the same.

## 4e. Findings during milestone 3 (media widget)

- **Media sessions without admin or package identity:** `GlobalSystemMediaTransportControlsSessionManager`
  works from an unpackaged desktop process. Its async calls must not be waited on from the UI
  thread (C++/WinRT refuses to block an STA), so Vitrail attaches a `Completed` handler, and every
  event (sessions changed, current session changed, media properties, playback info, timeline)
  only posts a message to the pill window. Bursts of events are coalesced into one refresh.
- **Covers:** `TryGetMediaPropertiesAsync().Thumbnail()` is a stream reference.
  `CreateStreamOverRandomAccessStream` plus WIC decodes it, scaled to 192 px premultiplied BGRA, on
  the worker thread that delivers the properties. Only the current track's cover is kept.
- **Position:** the timeline gives a position and the time it was taken (`LastUpdatedTime`). Vitrail
  extrapolates while playing and clamps to the end, so an app that loops without reporting a new
  position (the test page after a seek does this) shows the end until it reports again.
- **App names:** a session gives an app ID (an AUMID, or an exe name for some desktop apps).
  `shell:AppsFolder\<id>` through `SHCreateItemInKnownFolder` gives the Start menu name; the exe
  name without extension is the fallback.
- **Volume mixer:** Core Audio's `IAudioSessionManager2` on the default render device lists each
  app's audio sessions with `ISimpleAudioVolume`. Apps such as browsers open several sessions, so
  rows are grouped by process image path and a change is applied to all of them. Names come from
  the exe's `FileDescription`, icons from the exe with `PrivateExtractIcons` (`SHGetFileInfo` loaded the shell's icon machinery
  into Vitrail for good; see docs/measurements.md). The master row is `IAudioEndpointVolume`.
  All of this is read only while the panel is open.
- **Next to the Widgets button:** the tracker can't see inside the taskbar's XAML, so the styling DLL
  reports the right edge of `Taskbar.AugmentedEntryPointButton` (the Widgets button, when it is on
  the left third of the bar) to the host with `WM_APP+10`.
- **Battery saver:** under battery saver the panels' text was hard to read over busy windows,
  because the host backdrop is gone and only the light tint was left. Panels now draw a solid
  background in that case, like Windows' flyouts; pills stay see-through to match the taskbar.

## 4e2. Findings for the widget motion and energy saver (2026-12-07, build 26300)

- **Energy saver that starts by itself** (battery at 23 to 24%): `GUID_ENERGY_SAVER_STATUS` said 1 while
  `SYSTEM_POWER_STATUS.SystemStatusFlag`, `GUID_POWER_SAVING_STATUS` and `PowerManager.EnergySaverStatus`
  all still said off. DWM already drew host backdrops black, so Vitrail's windows came out near black
  next to the taskbar. Vitrail now goes by the first one too.
- **What the taskbar does then:** its acrylic brush falls back to #1C1C1C (measured: 25,25,27 with the
  default tint on top). The light value, #EEEEEE, is from Windows' theme resources and not measured.
- **Resizing a composition window can drop its content for one frame** (2 in about 25 unfolds, seen with
  desktop duplication). The monitor pill's window is therefore always as wide as the unfolded pill, and
  a window region leaves only the visible part. After that: 0 in 48 unfolds.
- **Redraws without a limit cost memory:** thousands of hover redraws in a burst took the private working
  set past 200 MB, and most of it stayed. Redraws are now at least 16 ms apart.
- **The taskbar in front of the pills:** while the taskbar itself has the focus, Windows puts it in a
  higher window band (`GetWindowBand` 6) that normal topmost windows can't reach. The pills stay visible
  through it, but clicks went to the taskbar until another window got the focus. Solved, see 4e3.

## 4e3. Findings for the pills' blur, their clicks and full-screen apps (2026-12-07, build 26300)

- **Black pills after energy saver:** DWM decides once whether a window gets a real host backdrop, when a
  window with `DWMWA_USE_HOSTBACKDROPBRUSH` is first shown. During energy saver it gets black, for good:
  a new brush, a new target or switching the attribute off and on don't help. First shown before energy
  saver, it keeps working. Without the attribute until energy saver is over, it works too. So `GlassWindow`
  sets the attribute only when there is a blur, and the first window waits for Windows to report the state.
- **The edge:** a XAML `Border` doesn't paint its background under its border, so the taskbar pills' edge is
  the bare blur plus the rim light. Vitrail's own windows had the tint there too, which made the edge
  darker. Now the same (measured on the top row: 255,192,168 against 253,193,170 on the tray).
- **Still different:** a host backdrop blurs only what is behind the visible shape. The clipboard button is
  40 px wide, so over a strong pattern it can take the colour of the one stripe behind it, while a wide
  pill averages many.
- **Clicks while the taskbar has the focus:** a window region on `Shell_TrayWnd` with holes where the pills
  are. Hit tests then reach the pill below, whatever the window band. The taskbar draws nothing there, and
  its XAML input and auto-hide are not affected.
- **Raising the taskbar over a full-screen app:** Explorer takes it out of the topmost windows and undoes
  any `SetWindowPos` to put it back in its `WM_WINDOWPOSCHANGING` (the call still returns true). With a
  subclass that has the last word there it works, without taking the focus, and Explorer's own auto-hide
  slides it in and out. The region that leaves only the app buttons keeps the top two rows: they are the
  strip that an auto-hidden taskbar leaves on the screen, and it reacts to the pointer there.
- **Putting it back:** it has to go behind the window that was full screen when it was raised. The window in
  front at that moment can be one of Vitrail's panels, and then the taskbar stayed on top of the app.
- **Full screen a moment later:** an app can take the focus before it fills the screen, so Vitrail looks
  again 0.5 and 2 seconds after the focus changed.

## 4f. Findings during milestone 5 (Start and Quick Settings, build 26300)

- **Processes:** Start is `StartMenuExperienceHost.exe` (packaged, not sandboxed, medium integrity;
  UWP XAML in `System32\Windows.UI.Xaml.dll` plus WinUI 2 and React Native). Its search box is a
  separate process, `SearchHost.exe`, which takes the focus when Start opens. Quick Settings is a
  XAML island (`ControlCenterWindow`) in `ShellHost.exe`, started by `sihost.exe`. Notifications and
  the calendar are in `ShellExperienceHost.exe`, which runs sandboxed (AppContainer, low integrity).
  Windows restarts Start and ShellHost within a second or two when they end, and an Explorer restart
  takes Start with it.
- **XAML Diagnostics is refused:** `InitializeXamlDiagnosticsEx` returns `0x80070490`
  (`ERROR_NOT_FOUND`) for Start and ShellHost, called from outside and from inside the process alike,
  with any endpoint name.
- **What works:** a `WH_GETMESSAGE` hook set on the target's GUI threads loads the DLL (no admin).
  On the XAML thread the tree is reachable directly: `Window::Current().Content()` for Start; for the
  island, `FocusManager::GotFocus` hands over an element when Quick Settings opens, and its root is
  found by walking up `VisualTreeHelper::GetParent`. There is no tree-change subscription without
  XAML Diagnostics, so the DLL checks its panels when the panel opens (focus, window activation) and
  when a panel unloads.
- **Start's window is hidden from enumeration:** `EnumWindows` and `EnumThreadWindows` don't return
  Start's `CoreWindow` (`WindowFromPoint` does while it is open), so the hook goes on every GUI
  thread of the process (`GetGUIThreadInfo` succeeds) rather than on one window's thread.
- **Blur:** a new `AcrylicBrush` (HostBackdrop) created in Start shows its fallback colour, and a
  Composition `HostBackdropBrush` draws black. Windows' own acrylic brushes in those panels do blur.
  The likely reason is that XAML decides whether acrylic may blur from the window's activation, and
  Start's window is never the active one (Search is). So Vitrail keeps Windows' brushes, sets their
  `TintOpacity` and `TintLuminosityOpacity` to 0 and lays its own tint and rim light over them. No
  extra Gaussian blur is possible there.
- **The same bug was on the taskbar (found and fixed during milestone 5):** the pills' own
  `AcrylicBrush` had never blurred in normal use. It showed its fallback tint, with sharp text
  visible through the pills, because the taskbar is almost never the active window. The Gaussian
  sprite (a Composition `HostBackdropBrush`) drew black in Explorer, both with Windows' acrylic hidden
  and with it showing. The pills now use the taskbar's own `BackgroundFill` acrylic brush with its
  tint turned off (restored on quit), and `Blur=gaussian` is the same as acrylic on the taskbar. Check
  over a dark window's edge: outside the pill the edge jumps from 25 to 128 brightness within 2 px,
  and inside the pill it ramps smoothly from 66 to 126 over about 36 px.
- **Unloading:** after revoking its event handlers and removing its elements, the DLL drops the
  reference it took on itself with `FreeLibraryAndExitThread`. Tested: both processes kept running.

## 5. Proposed milestones (after the choice)

0. Skeleton: tray icon, settings file, kill switch hotkey, safe mode, measurement script.
1. Goal 1: glass pills on the taskbar (DLL, reapply after explorer restart, full restore on quit).
2. Goal 2: system monitor pill and panel.
3. Goal 3: media widget and volume mixer.
4. Goal 4: clipboard history (done: every image on disk, only thumbnails in RAM while the panel is
   open) and notepad.
5. Goal 5: Start menu and flyout glass.

## Sources

- https://github.com/TranslucentTB/TranslucentTB (LICENSE.md, ExplorerTAP/visualtreewatcher.cpp)
- https://github.com/TranslucentTB/TranslucentTB/issues/1017
- https://github.com/ramensoftware/windhawk (LICENSE)
- https://github.com/ramensoftware/windhawk-mods (mods/windows-11-taskbar-styler.wh.cpp)
- https://github.com/ramensoftware/windows-11-taskbar-styling-guide
- https://github.com/ramensoftware/windhawk-mods/issues/7264
- https://windowsreport.com/windows-11-kb5132061-breaks-windhawk-mods-but-a-temporary-fix-is-available/
- https://learn.microsoft.com/en-sg/answers/questions/1805240/changing-taskbar-(shell-traywnd)-color-to-transpar
- https://docs.rs/crate/uzor/1.0.42/source/src/macos/animations/dock.rs (Dock magnification curve)
- https://lists.apple.com/archives/cocoa-dev/2001/Aug/msg01607.html (how the Dock magnifies)
- https://invent.kde.org/plasma/latte-dock/-/issues/104 (parabolic zoom in Latte Dock)
- https://support.apple.com/guide/mac-help/mchlp1119 (Dock magnification setting)
- https://eshop.macsales.com/blog/wp-json/wp/v2/posts/39477 (Dock magnification sizes)
