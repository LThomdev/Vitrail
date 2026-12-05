#pragma once

#include "../../shared/common.h"

namespace vitrail::monitor {

// [Monitor] section of settings.ini.
struct MonitorSettings {
  enum class Position { Auto, Right, Left };

  bool enabled = true;
  Position position = Position::Auto;  // which gap on the taskbar the pill sits in
  bool folded = false;                 // pill shows only CPU and RAM

  // Saves Folded (the pill's arrow toggles it).
  static void SaveFolded(bool folded);

  static MonitorSettings Load();
  // Adds a commented [Monitor] section to settings.ini if it has none (for files from older versions).
  static void WriteDefaultsIfMissing();
};

}  // namespace vitrail::monitor
