#pragma once

#include "common.h"

namespace vitrail {

// Vitrail.exe --settings: the settings window, a process of its own that exists only while the window
// is open (its UI framework would otherwise stay in the host's memory). It edits settings.ini, which
// the host applies right away, and keeps presets in presets.ini.
int RunSettingsWindow(HINSTANCE instance);

}  // namespace vitrail
