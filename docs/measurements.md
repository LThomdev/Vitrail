# Measurements

Private working set in MB. CPU is the average over the window, as a percentage of all logical processors.
Explorer and dwm deltas compare with a baseline taken while Vitrail was not running, so they are approximate.

| Date | Label | Window (s) | Vitrail processes | Vitrail MB (peak) | Vitrail CPU % | explorer delta MB | dwm delta MB | explorer / dwm CPU % (baseline) | Budget total MB | Result |
|---|---|---|---|---|---|---|---|---|---|---|
| 2026-12-04 18:49 | M0 idle (tray, hotkey) | 60 | 1 | 1.1 (1.1) | 0 | -27.2 | 0.7 | not recorded | 1.1 | PASS |
| 2026-12-04 19:54 | M1 idle, glass on (acrylic) | 60 | 1 | 1.1 (1.1) | 0 | -0.9 | 0.1 | explorer 0.027% (baseline 0.09%), dwm 0.113% (baseline 0.101%) | 1.1 | PASS |
| 2026-12-04 19:55 | M1 after quit (DLL dormant in Explorer) | 30 | 0 | 0 (0) | 0 | -1.0 | 0.1 | explorer 0.036% (baseline 0.09%), dwm 0.123% (baseline 0.101%) | 0 | PASS |
| 2026-12-04 20:36 | M2 idle, glass on, monitor pill on | 60 | 1 | 30 (30.1) | 0.046 | 0.7 | 3.1 | explorer 0.056% (baseline 0.013%), dwm 0.146% (baseline 0.102%) | 31.1 | PASS |
| 2026-12-04 20:37 | M2 monitor panel open (charts, process list) | 30 | 1 | 32.8 (32.8) | 0.185 | 1.4 | 4.2 | explorer 0.022% (baseline 0.013%), dwm 0.382% (baseline 0.102%) | 33.8 | PASS |
| 2026-12-04 20:38 | M2 idle again after closing the panel | 30 | 1 | 32.8 (32.8) | 0.026 | 101.9 | 4.3 | explorer 0.981% (baseline 0.013%), dwm 0.066% (baseline 0.102%) | 134.8 | FAIL |
| 2026-12-04 20:46 | M2 rerun: idle, glass on, monitor pill on | 60 | 1 | 20 (20) | 0.026 | -2.3 | -1.9 | explorer 0.037% (baseline 0.498%), dwm 0.075% (baseline 0.077%) | 20 | PASS |
| 2026-12-04 20:47 | M2 rerun: monitor panel open | 30 | 1 | 32.8 (32.8) | 0.305 | -2.3 | -0.8 | explorer 0.018% (baseline 0.498%), dwm 0.433% (baseline 0.077%) | 32.8 | PASS |
| 2026-12-04 20:47 | M2 rerun: idle after closing the panel | 30 | 1 | 32.8 (32.8) | 0.015 | -1.4 | -0.8 | explorer 0.011% (baseline 0.498%), dwm 0.045% (baseline 0.077%) | 32.8 | PASS |
| 2026-12-04 21:45 | Dock magnify: idle, all effects on | 60 | 1 | 30 (30) | 0.031 | -0.1 | 0.2 | explorer 0.009% (baseline 0.015%), dwm 0.075% (baseline 0.029%) | 30 | PASS |
| 2026-12-04 21:46 | Dock magnify: idle after hover sweeps | 30 | 1 | 30 (30) | 0.063 | -3.0 | 16.6 | explorer 0.018% (baseline 0.015%), dwm 0.044% (baseline 0.029%) | 30 | PASS |
| 2026-12-04 23:07 | Dock magnify: idle, all effects on | 60 | 1 | 20 (20) | 0.027 | 0.4 | 0.1 | explorer 0.022% (baseline 0.004%), dwm 0.051% (baseline 0.026%) | 20 | PASS |
| 2026-12-04 23:09 | Dock magnify: idle after hover sweeps | 30 | 1 | 29.9 (29.9) | 0.029 | 66.4 | 6.4 | explorer 0.069% (baseline 0.004%), dwm 0.065% (baseline 0.026%) | 95.9 | FAIL |
| 2026-12-04 23:11 | Dock magnify: idle, all effects on | 60 | 1 | 20 (20) | 0.026 | 0.0 | 0.0 | explorer 0.011% (baseline 0.03%), dwm 0.059% (baseline 0.081%) | 20 | PASS |
| 2026-12-04 23:12 | Dock magnify: idle after hover sweeps | 30 | 1 | 30 (30) | 0.004 | 5.0 | 2.3 | explorer 0.007% (baseline 0.03%), dwm 0.047% (baseline 0.081%) | 35 | PASS |
| 2026-12-05 01:50 | Dock magnify: idle, all effects on | 60 | 1 | 20 (20) | 0.024 | 0.3 | 0 | explorer 0.035% (baseline 0.011%), dwm 0.052% (baseline 0.056%) | 20 | PASS |
| 2026-12-05 01:52 | Dock magnify: idle after hover sweeps | 30 | 1 | 30.1 (30.1) | 0.018 | 6.4 | 3.1 | explorer 0.051% (baseline 0.011%), dwm 0.124% (baseline 0.056%) | 36.1 | PASS |
| 2026-12-05 02:32 | Settings window (closed), idle | 60 | 1 | 20.1 (20.1) | 0.029 | 24.8 | 6.2 | explorer 0.055% (baseline 0.011%), dwm 0.072% (baseline 0.056%) | 45.1 | PASS |
| 2026-12-05 02:34 | Settings window open, idle | 60 | 2 | 57.8 (57.9) | 0.035 | 24.4 | 6.7 | explorer 0.033% (baseline 0.011%), dwm 0.127% (baseline 0.056%) | 81.9 | FAIL |
| 2026-12-05 03:44 | Pill fold, Task Manager click, battery-saver glass | 60 | 1 | 20.1 (20.1) | 0.026 | 40.1 | 17.6 | explorer 0.04% (baseline 0.011%), dwm 0.104% (baseline 0.056%) | 60.1 | PASS |
| 2026-12-05 04:24 | M3 media widget, nothing playing (pill hidden) | 60 | 1 | 20.3 (20.4) | 0.013 | 1.3 | 0.1 | explorer 0.017% (baseline 0.029%), dwm 0.087% (baseline 0.081%) | 21.4 | PASS |
| 2026-12-05 04:25 | M3 media widget, track playing (pill shown, panel closed) | 60 | 1 | 21.3 (21.4) | 0.015 | 1.2 | -0.7 | explorer 0.017% (baseline 0.029%), dwm 0.074% (baseline 0.081%) | 22.4 | PASS |
| 2026-12-05 04:26 | M3 media panel open (mixer refresh each second) | 40 | 1 | 38.7 (38.7) | 0.033 | -1.4 | 3.0 | explorer 0.03% (baseline 0.029%), dwm 0.124% (baseline 0.081%) | 38.7 | PASS |

## Notes

- **M0:** Vitrail is a single 1.1 MB process with 0% CPU over 60 s (no timers; it only wakes for tray,
  hotkey and Explorer messages). It loads nothing into explorer.exe or dwm.exe. The explorer delta
  (-27.2 MB) and dwm delta (+0.7 MB) are normal drift between the baseline and the measurement, not
  caused by Vitrail.
- **M1:** The baseline was taken on a freshly restarted Explorer after it had settled for 60 s. The
  "explorer" group sums two processes: the shell and a File Explorer COM factory process.
  - The shell process measured exactly 109.1 MB both with the glass on and after quitting. The DLL's
    own cost in Explorer is too small to separate from drift (under 1 MB).
  - Explorer's CPU while idle and styled (0.03%) is no higher than its baseline (0.09%). The DLL has no
    timers, and its layout handler only does work when a button moves.
  - dwm.exe went up by 0.1 MB, and its CPU went from 0.10% to 0.11%. Both are within noise. The
    acrylic pills use the same backdrop blur that the stock taskbar already uses.
  - The peak of the explorer group during the first sample (208.9 MB) comes from the short-lived
    `explorer.exe "Vitrail.exe"` launcher that the test uses. It is not Vitrail.
  - The inject helper process only lives for about 0.1 s while the DLL loads, so it doesn't show up
    in a 5 s sampling window.
  - These rows were measured before the final retry and crash-guard fixes in the host. Those fixes
    only change what happens when Explorer is starting or restarting, not the idle state.
- **M2:** Two runs. The first one (20:36 to 20:38) used a baseline from an Explorer that had only been
  running for about 3 minutes, so its last row is wrong, as explained below. The rerun (20:46 to 20:47)
  is the one to go by.
  - Vitrail itself: 20 to 30 MB with the monitor pill (the figure varied between runs), 32.8 MB peak
    with the panel open. The memory doesn't go back down after the panel closes, but it doesn't grow
    with more opens either. Most of the rise from M1's 1.1 MB is the one-time graphics stack (Direct3D
    11 device, Direct2D, DirectWrite, Windows.UI.Composition). The widgets of milestones 3 and 4 will
    share it.
  - CPU while idle: 0.015% to 0.05% (one sample a second, and the pill redraws only when a value
    changes). With the panel open, 0.2% to 0.3%, plus about 0.3% in dwm.exe to redraw the charts
    once a second. Both go back to idle levels when the panel closes.
  - explorer.exe: Vitrail adds nothing measurable. The monitor runs in Vitrail's own process, and the
    styling DLL is the same as in M1.
  - dwm.exe: a few MB at most (the pill and panel surfaces), within drift.
  - **The FAIL row (20:38, explorer +101.9 MB) is not caused by Vitrail.** Windows Explorer loads a
    second batch of components about 5 minutes after it starts. Its private working set jumps from
    about 110 MB to about 212 MB, and it loads about 55 more DLLs. A fresh Explorer was logged with
    Vitrail never started: it stayed at 108 to 110 MB for 287 s, then went to 204.9 MB at 302 s and
    212.6 MB at 318 s, with 343 to 352 modules. The 20:38 measurement crossed that point. Its baseline
    was taken before it, so the whole jump showed up as a delta. To measure Explorer, take the
    baseline at least 6 minutes after Explorer starts.
- **Taskbar button effects (magnify, round highlights, no hover highlight), after M2:** they run in
  the styling DLL inside Explorer. Measured on the shell process with Vitrail running, over 10 s
  sweeps of the mouse back and forth across the app icons: 1.53% and 1.47% CPU with magnify on, 1.16%
  with magnify off (percent of all 14 logical processors). So magnify costs about 0.35% while the
  mouse is moving over the icons. Idle with the effects on (mouse elsewhere, 30 s): 0.033%. The
  effects have no timers. They only react to pointer moves over the buttons and to the buttons' own
  state changes. Their memory was not measured on its own (it is a few small objects per button).
  Vitrail's own process is unchanged.
- **Dock magnify (replaces the subtle magnify above), measured 21:45 on an Explorer 6.5 minutes old.**
  Explorer's baseline was taken with Vitrail quit.
  - Idle with all effects on: Vitrail 30 MB and 0.03% CPU, Explorer -0.1 MB and 0.009% CPU (baseline
    0.015%), dwm +0.2 MB. Nothing runs while the pointer is away from the icons: the per-frame
    updates and the 120 ms "pointer left" check only run while the icons are magnified.
  - 10 s sweeps back and forth across the icons (percent of all 14 logical processors): Explorer
    1.09% and 0.95% with magnify on, 0.99% with it off. dwm 1.14% and 1.28% with magnify on, 0.97%
    off. So magnify costs about 0.2% in dwm and nothing measurable in Explorer while it animates.
    Most of the cost of hovering is Explorer's own tooltips and window previews.
  - Memory: the overlay holds one full-size icon per app (48 px, about 9 KB each) and a window the
    width of the taskbar. Explorer's figure doesn't change measurably. After two sweeps with magnify on,
    dwm was about 3 MB higher than after two with it off. That is within the drift described next.
  - **The +16.6 MB dwm row (21:46) is not caused by Vitrail.** dwm's private memory goes up by about
    1 MB for each 10 s sweep across the taskbar, and doesn't come back. It did the same in all three
    runs: magnify on (1.1 MB a sweep over 8 sweeps), magnify off (0.8 MB a sweep over 6), and Vitrail
    quit (0.8 MB a sweep over 6, 110.6 to 115.3 MB). That growth comes from Windows' own hover
    tooltips and thumbnails.
- **Dock magnify with pop-out hover and clicks on the enlarged tops, measured 23:07 to 23:12.** The
  15 ms cursor timer and the mouse hook exist only while the pointer is on the part of an icon above
  the bar, so idle and sweep costs are unchanged: idle Vitrail 20 MB and 0.026% CPU, Explorer 0.011%,
  dwm 0.059% (23:11). After the sweeps (23:12): Explorer +5.0 MB, dwm +2.3 MB, 35 MB of 80 MB.
  - **The 23:09 FAIL row is a broken run.** The sweep part of the script failed in a fresh shell (a
    .NET type it uses wasn't loaded), and between that run's baseline and its last reading Explorer
    grew 66 MB. The rerun from a new baseline two minutes later found +5 MB. Explorer ended at 170 MB,
    below the 205 to 213 MB a stock Explorer reaches after its delayed load (see above), so this looks
    like that delayed load arriving late, after a baseline taken 6.5 minutes in. It did not happen
    again in the rerun.
- **Settings window and the new glass options (outline, rim colour, accent and light tints), measured
  2026-12-05 02:3x.** Window closed: Vitrail 20.1 MB and 0.029% CPU, Explorer +24.8 MB (the tap,
  as before), dwm +6.2 MB: 45 MB of 80 MB, PASS. The theme and accent listener adds no timer; it
  only acts on Windows' broadcast.
  - **Window open: 81.9 MB of 80 MB, FAIL by 2 MB.** The settings process (`Vitrail.exe
    --settings`) uses 37.8 MB of private working set (56 MB private bytes), idle at 0% CPU. Most of that is
    the system XAML framework that any XAML Islands window loads (not measured separately). Dropping the acrylic preview changed nothing (38.0 MB). The colour
    pickers are only created when their flyout first opens: one open picker adds about 3 MB. The
    process exits when the window closes, so the overrun lasts only while the window is open.
    Decided 2026-12-05: the 80 MB budget applies to Vitrail running in the tray, so this row's FAIL
    is accepted. The window's own cost is still measured and reported.
- **Monitor pill fold, right-click to Task Manager, battery-saver glass, parked-button fix,
  measured 2026-12-05 03:4x** (on battery, battery saver on). Vitrail 20.1 MB and 0.026% CPU; the
  fold, the right-click and the power-setting notifications add nothing measurable. Explorer +40 MB
  and dwm +17.6 MB against a baseline taken at 01:49 in an earlier Explorer session; this Explorer had
  also opened Task Manager and Paint (thumbnails, icon caches), so the higher Explorer and dwm deltas
  are not comparable with the 02:3x row. 60 MB of 80 MB, PASS.
  - test-buttons failed its magnify size checks once in this session: with battery saver on the
    pills have no blur, so whatever is behind the taskbar shows through, and the pixel measurement
    counted it (the unmagnified icon "measured" 51 px on a 48 px bar). The rerun passed 12 of 12.
- **Milestone 3, media widget and volume mixer, measured 2026-12-05 04:2x** (plugged in, battery
  saver off). Baseline taken 6.5 minutes after an Explorer restart, with Vitrail quit.
  - Nothing playing (pill hidden): Vitrail 20.3 MB and 0.013% CPU, the same as before M3 (20.1 MB).
    The media session events are push notifications; nothing polls.
  - Track playing, pill shown, panel closed: 21.3 MB (+1 MB for the pill, its cover and the session
    objects) and 0.015% CPU.
  - Panel open: 38.7 MB and 0.033% CPU (the mixer is read once a second). The 04:26 row was taken
    with the first version, which got app icons through `SHGetFileInfo`. That loaded the shell's icon
    machinery (comctl32, thumbcache, urlmon and others) into Vitrail and kept it after the panel
    closed: memory stayed at 38 to 40 MB. Icons now come from the program files themselves
    (`PrivateExtractIcons`), and the Core Audio objects are released when the panel closes. Measured
    again with that change from the same starting point (32.2 MB with the pill shown): panel open
    37.1 MB, closed 37.0 MB, open and closed a second time 38.1 MB. So the panel's lasting cost is
    about 5 MB; what it keeps is mostly the graphics driver's memory for drawing a larger window. A
    DXGI `Trim` when the panel closed gave nothing back, so it was not kept.
  - Vitrail's own figure about 30 to 70 seconds after starting varies between runs with the same
    settings: 20.3, 20.5, 30.1 and 30.2 MB with nothing playing, 31.8 and 32.2 MB with a track
    playing. What decides it wasn't found; it isn't the media widget, which was idle in four of
    those starts. The highest figure seen with the current code is 38.1 MB, after opening the media
    panel twice (40.0 MB with the first version's shell icons). With Explorer's +25 MB for the
    styling DLL measured in earlier rows, that is about 63 MB of 80 MB.
  - Explorer +1.3 MB and dwm +0.1 MB in these rows, lower than the +25 MB of earlier rows. Those
    earlier baselines were taken in a different Explorer session; this one is comparable only with
    itself.
- **Milestone 5, Start and Quick Settings glass, measured 2026-12-05 15:4x** (plugged in, battery
  saver off, acrylic). Private working set, peak of four samples 40 s after opening Start and Quick
  Settings once; CPU over the 20 s after that. "Without" is freshly restarted shell processes with
  Vitrail quit; "with" is the same after Vitrail loaded the glass into them.
  - StartMenuExperienceHost: 91.6 MB without, 92.8 MB with (+1.2 MB). CPU 0 and 0.028%.
  - ShellHost (Quick Settings): 56.8 MB without, 58.0 MB with (+1.2 MB). CPU 0.006% both.
  - Vitrail itself: 30.3 MB and 0.033% CPU, inside its usual 20 to 32 MB range. The host side only
    watches the two processes (wait handles, no polling).
  - Budget: Vitrail about 30 MB, Explorer's styling DLL about 25 MB (earlier rows), Start and Quick
    Settings about 2.5 MB: about 58 MB of 80 MB, PASS. The DLL does nothing until a panel opens or
    the settings change.
- **Milestone 4a, clipboard history, measured 2026-12-07 14:0x**. Private working set of
  Vitrail.exe, sampled every 3 ms for the peaks.
  - Started with an empty history: 29.6 MB, inside its usual 20 to 32 MB range. After 40 texts of 900
    characters: 29.6 MB.
  - Storing a 3840 x 2160 image: peak 31.6 MB, back to 29.6 MB afterwards, three times in a row. The
    same when the copying app offers only raw pixels (`CF_DIB`): peak 31.3 MB. Windows' commit counter
    agrees: its peak rose 1.6 MB over three such images. The uncompressed bitmap (32 MB) is held by GDI
    outside the process for that moment and encoded in strips of 64 lines.
  - Panel open with three images and 41 texts: 34.6 MB; closed again: 33.7 MB. What stays is like the
    other panels' (the graphics driver's memory for a larger window).
  - Idle CPU over 30 s: 0.026%, the monitor pill's once-a-second sample. The clipboard adds no timer.
  - Budget: Vitrail about 34 MB, plus about 25 MB in Explorer and 2.5 MB in Start and Quick Settings
    from earlier rows (those DLLs' code didn't change, and they were not measured again, nor was dwm):
    about 61 MB of 80 MB, PASS.
  - Other programs' copies: with Vitrail running, 120 plain copies 151 and 230 ms apart never found the
    clipboard busy. At 20 ms apart it was busy 8 times of 60 (5 without Vitrail), held by Explorer and
    Parsec each time.
- **Widget motion, measured 2026-12-07 14:4x to 15:1x** (on battery, energy saver on). Private working
  set of Vitrail.exe.
  - Started: 29.7 MB, as before. After one unfold and fold 30.6 MB, monitor panel open 32.4 MB, closed
    32.4 MB, clipboard panel open and closed 32.9 MB.
  - Opening and closing the monitor panel 360 times: 37.1 MB. The version before the animations went to
    40.5 MB in 200 times, so this is the drawing, not the motion.
  - 8,000 hover events on the pill in bursts: 33.0 MB (101 MB before redraws were limited to one per
    16 ms). 2,000 more on the panel: 35.2 MB (261 MB before).
  - Idle CPU over 40 s: 0.033%. The animations leave no timer behind.
  - Budget: Vitrail about 33 MB, plus about 25 MB in Explorer and 2.5 MB in Start and Quick Settings from
    earlier rows (not measured again, nor was dwm): about 61 MB of 80 MB, PASS.
- **App bar over full-screen apps, measured 2026-12-07 17:1x** (charging, energy saver off). Private
  working set, CPU over 30 s.
  - Desktop: Vitrail 29.6 MB, 0.007%. With a full-screen app in front (edge window waiting): 29.5 MB,
    0.000%.
  - Explorer had 146.4 MB and 143.8 MB in the same two moments, minutes after a restart and without a
    baseline, so what the DLL adds there was not measured again.
  - Budget: Vitrail about 30 MB (33 MB after opening panels, from the row above), plus about 25 MB in
    Explorer and 2.5 MB in Start and Quick Settings from earlier rows: about 61 MB of 80 MB, PASS.
