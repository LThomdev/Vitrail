#pragma once

#include "../../shared/common.h"

namespace vitrail::clipboard {

// [Clipboard] section of settings.ini.
struct ClipboardSettings {
  bool enabled = true;
  bool pill = true;          // the button on the taskbar; the hotkey works without it
  bool images = true;        // keep copied images, not only text
  bool pasteOnClick = true;  // choosing an item also pastes it into the window that was in front
  int maxItems = 200;        // unpinned items kept
  int keepDays = 30;         // unpinned items older than this go; 0 = no age limit
  UINT hotkeyModifiers = MOD_WIN | MOD_ALT;
  UINT hotkeyKey = 'V';  // 0 = no hotkey
  bool operator==(const ClipboardSettings&) const = default;

  static ClipboardSettings Load();
  // Adds a commented [Clipboard] section to settings.ini if it has none.
  static void WriteDefaultsIfMissing();
};

}  // namespace vitrail::clipboard
