# Measurements

Private working set in MB. CPU is the average over the window, as a percentage of all logical processors.
Explorer and dwm deltas compare with a baseline taken while Vitrail was not running, so they are approximate.

| Date | Label | Window (s) | Vitrail processes | Vitrail MB (peak) | Vitrail CPU % | explorer delta MB | dwm delta MB | explorer / dwm CPU % (baseline) | Budget total MB | Result |
|---|---|---|---|---|---|---|---|---|---|---|
| 2026-12-04 18:49 | M0 idle (tray, hotkey) | 60 | 1 | 1.1 (1.1) | 0 | -27.2 | 0.7 | not recorded | 1.1 | PASS |
| 2026-12-04 19:54 | M1 idle, glass on (acrylic) | 60 | 1 | 1.1 (1.1) | 0 | -0.9 | 0.1 | explorer 0.027% (baseline 0.09%), dwm 0.113% (baseline 0.101%) | 1.1 | PASS |
| 2026-12-04 19:55 | M1 after quit (DLL dormant in Explorer) | 30 | 0 | 0 (0) | 0 | -1.0 | 0.1 | explorer 0.036% (baseline 0.09%), dwm 0.123% (baseline 0.101%) | 0 | PASS |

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
