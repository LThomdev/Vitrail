#pragma once

#include "common.h"

namespace vitrail {

// Stored in %LOCALAPPDATA%\Vitrail\settings.ini.
struct Settings {
  bool safeMode = false;  // persistent safe mode: never modify the shell

  // Kill switch hotkey. Default Ctrl+Alt+Shift+F12.
  UINT killModifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT;
  UINT killKey = VK_F12;

  static Settings Load();
  void Save() const;
};

}  // namespace vitrail
