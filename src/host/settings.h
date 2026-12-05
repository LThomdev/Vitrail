#pragma once

#include "common.h"

namespace vitrail {

// Stored in %LOCALAPPDATA%\Vitrail\settings.ini.
struct Settings {
  bool safeMode = false;  // persistent safe mode: never modify the shell
  bool startWithWindows = true;  // start Vitrail when you sign in (HKCU Run key, no admin)
  bool startInTray = true;       // false: open the settings window whenever Vitrail starts

  // Kill switch hotkey. Default Ctrl+Alt+Shift+F12.
  UINT killModifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT;
  UINT killKey = VK_F12;

  static Settings Load();
  void Save() const;
};

// Crash guard: remembers when Explorer restarted while Vitrail had restyled it.
// Records one restart and returns true when there were 2 or more within 5 minutes.
bool RecordExplorerRestart();

// Adds or removes Vitrail's entry under HKCU\Software\Microsoft\Windows\CurrentVersion\Run so it
// matches `on`. Only ever touches its own "Vitrail" value.
void ApplyStartWithWindows(bool on);
void ResetExplorerRestarts();

}  // namespace vitrail
