# Measurements

Private working set in MB. CPU is the average over the window, as a percentage of all logical processors.
Explorer and dwm deltas compare with a baseline taken while Vitrail was not running, so they are approximate.

| Date | Label | Window (s) | Vitrail processes | Vitrail MB (peak) | Vitrail CPU % | explorer delta MB | dwm delta MB | Budget total MB | Result |
|---|---|---|---|---|---|---|---|---|---|
| 2026-12-04 18:49 | M0 idle (tray, hotkey) | 60 | 1 | 1.1 (1.1) | 0 | -27.2 | 0.7 | 1.1 | PASS |

## Notes

- **M0:** Vitrail is a single 1.1 MB process with 0% CPU over 60 s (no timers; it only wakes for tray,
  hotkey and Explorer messages). It loads nothing into explorer.exe or dwm.exe. The explorer delta
  (-27.2 MB) and dwm delta (+0.7 MB) are normal drift between the baseline and the measurement, not
  caused by Vitrail.
