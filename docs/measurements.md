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
